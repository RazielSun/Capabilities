# Copyright (c) 2026 Aleksandr Kardakov. Licensed under the MIT License. See LICENSE.
"""Compare CapabilityNetLog traces of one multi-process run.

Usage: python -I net_compare.py <run dir>   (reads every *.netlog in the folder)

Checks, per actor and control epoch, that every crumb the control side sent ('send') was applied ('apply')
in the same order and with the same kind/capability on every other process that had the actor, except
crumbs older than a late joiner's snapshot and crumbs the server rejected. After the quiesce point every
process logs its crumb state ('state' notes): active crumb capabilities and network blocks must be identical
on every process that has the actor. Movement-trail poses are matched per (actor, control epoch); remote
poses whose time is outside that epoch's control samples (a stale clock) are problems. Reports end-to-end latency
(wall clock, valid because all processes run on one machine), schedule cost and bandwidth from 'stats'
lines. Writes summary.json and exits 1 on any mismatch.
"""
import json
import os
import re
import statistics
import sys
from collections import defaultdict

PAIR = re.compile(r'(\w+)=("[^"]*"|\S+)')


def parse(path):
    events = []
    with open(path, encoding='utf-8', errors='replace') as handle:
        for line in handle:
            fields = {k: v.strip('"') for k, v in PAIR.findall(line)}
            if 'ev' in fields:
                events.append(fields)
    return events


def pct(values, q):
    if not values:
        return None
    ordered = sorted(values)
    return ordered[min(len(ordered) - 1, int(round(q * (len(ordered) - 1))))]


def main(run):
    procs = {}
    for name in sorted(os.listdir(run)):
        if name.endswith('.netlog'):
            procs[name[:-len('.netlog')]] = parse(os.path.join(run, name))
    if not procs:
        print('no .netlog files in', run)
        return 1

    sends = defaultdict(list)            # (actor, epoch) -> [send events] from the control process
    applies = defaultdict(lambda: defaultdict(list))  # proc -> (actor, epoch) -> [apply events]
    rejected = set()                     # (actor, epoch, seq)
    server_seen = set()                  # (actor, epoch, seq) the server received or rejected
    lost_destroy = []                    # crumbs pending when the actor was destroyed (never sent)
    superseded = defaultdict(set)        # proc -> (actor, epoch, seq) it ignored because it controls a newer epoch
    epoch_changes = defaultdict(list)    # actor -> [(wall, new epoch)] on the server
    snapshots = defaultdict(dict)        # proc -> actor -> (epoch, seq)
    seen_actor = defaultdict(set)        # proc -> actors it logged anything about
    first_seen = defaultdict(dict)       # proc -> actor -> wall time of its first line about the actor
    stats = {}
    first_stats = {}                     # proc -> first stats line taken while connected (traffic rates)
    finals = {}
    ctl_poses = defaultdict(list)        # (actor, epoch) -> [(ctime, x, y, z)] from the control side
    rem_poses = defaultdict(list)        # proc -> [(actor, epoch, ctime, x, y, z)] played back by movement trail
    states = defaultdict(dict)           # actor -> proc -> (active, blocks, queue, resync)
    reconciles = defaultdict(int)        # proc -> rejection reconciles
    gaps = defaultdict(int)              # proc -> relay gaps detected
    never_played = defaultdict(set)      # proc -> actors destroyed there before they began play (crumbs moot)
    seen_epochs = defaultdict(list)      # (proc, actor) -> [(wall, epoch)] when that process learned an epoch
    resyncs = defaultdict(list)          # proc -> [(actor, epoch, up to seq)] recovered from the snapshot after a gap
    ctl_wall = defaultdict(list)         # actor -> [(wall, x, y, z)] control samples by wall clock
    srv_poses = defaultdict(list)        # actor -> [(wall, x, y, z)] server view of client-controlled pawns
    for proc, events in procs.items():
        for e in events:
            actor = e.get('actor')
            if actor and actor != '-':
                seen_actor[proc].add(actor)
                first_seen[proc].setdefault(actor, float(e['wall']))
            ev = e['ev']
            if e.get('role') in ('lserver', 'dserver'):
                if ev in ('recv',) or ev.startswith('reject'):
                    server_seen.add((actor, e['epoch'], e.get('seq')))
                elif ev == 'epoch':
                    epoch_changes[actor].append((float(e['wall']), int(e['epoch'])))
            if ev == 'send':
                sends[(actor, e['epoch'])].append(dict(e, proc=proc))
            elif ev == 'apply':
                applies[proc][(actor, e['epoch'])].append(e)
            elif ev.startswith('reject'):
                rejected.add((actor, e['epoch'], e['seq']))
            elif ev == 'superseded':
                superseded[proc].add((actor, e['epoch'], e['seq']))
            elif ev == 'lost-destroy':
                lost_destroy.append((proc, actor, e.get('seq'), e.get('cap'), e.get('kind'), e['epoch']))
            elif ev == 'note' and e.get('note', '').startswith('snapshot'):
                m = re.search(r'epoch=(\d+) seq=(\d+)', e['note'])
                if m and 'first=1' in e['note'] or (m and 'first=' not in e['note']):
                    snapshots[proc][actor] = (m.group(1), int(m.group(2)))
            elif ev == 'note' and e.get('note', '').startswith('state '):
                m = re.search(r'active=(\S+) blocks=(\S+) queue=(\d+) resync=(\d+)', e['note'])
                if m:
                    states[actor][proc] = (m.group(1), m.group(2), int(m.group(3)), int(m.group(4)), e.get('ctl'))
            elif ev == 'note' and e.get('note', '').startswith('reconcile'):
                reconciles[proc] += 1
            elif ev == 'note' and e.get('note', '').startswith('gap'):
                gaps[proc] += 1
            elif ev == 'epoch':
                seen_epochs[(proc, actor)].append((float(e['wall']), int(e['epoch'])))
            elif ev == 'note' and e.get('note', '').startswith('dropped-before-beginplay'):
                never_played[proc].add(actor)
            elif ev == 'note' and e.get('note', '').startswith('resync'):
                m = re.search(r'epoch=(\d+) from=(\d+) to=(\d+)', e['note'])
                if m:
                    resyncs[proc].append((actor, m.group(1), int(m.group(3))))
            elif ev == 'stats':
                # keep the last line taken while connected (a client returning to its entry map reports 0 B/s)
                if int(e.get('conns', '0') or 0) > 0 or proc not in stats:
                    stats[proc] = e
                if int(e.get('conns', '0') or 0) > 0 and 'out_total' in e and proc not in first_stats:
                    first_stats[proc] = e
            elif ev == 'final':
                finals[proc] = e
            elif ev == 'pose-ctl':
                ctl_poses[(actor, e['epoch'])].append((float(e['ctime']), float(e['x']), float(e['y']), float(e['z'])))
                ctl_wall[actor].append((float(e['wall']), float(e['x']), float(e['y']), float(e['z'])))
            elif ev == 'pose-srv':
                srv_poses[actor].append((float(e['wall']), float(e['x']), float(e['y']), float(e['z'])))
            elif ev == 'pose-rem':
                rem_poses[proc].append((actor, e['epoch'], float(e['ctime']), float(e['x']), float(e['y']), float(e['z'])))

    # The last moments of a run are racy (processes stop at different times): ignore crumbs sent in the final 3 s.
    end_wall = min((float(evts[-1]['wall']) for evts in procs.values() if evts), default=0.0)
    cutoff = end_wall - 3.0

    problems = []
    summary_engine_drops = []
    latency = defaultdict(list)
    checked = 0
    for (actor, epoch), sent in sends.items():
        sender = sent[0]['proc']
        def engine_dropped(crumb):
            # A client's last RPC for a shared object can race the server taking control back (the engine drops RPCs
            # from a connection that no longer owns the actor): never seen by the server, epoch ended right after.
            if (actor, epoch, crumb['seq']) in server_seen or sender in ('server',):
                return False
            wall = float(crumb['wall'])
            if any(int(new) > int(epoch) and wall - 0.5 <= w <= wall + 0.5 for w, new in epoch_changes.get(actor, [])):
                return True
            # In flight at the handover: the server had moved to a newer epoch before the send, and the sender only
            # learned it afterwards (it still believed it had control). Under lag this window is a round trip long.
            moved = [w for w, new in epoch_changes.get(actor, []) if int(new) > int(epoch) and w <= wall]
            learned = [w for w, ep in seen_epochs.get((sender, actor), []) if ep > int(epoch)]
            return bool(moved) and (not learned or min(learned) >= wall)
        dropped_by_engine = [s for s in sent if engine_dropped(s)]
        summary_engine_drops.extend(dropped_by_engine)
        lost = {seq for p_, a_, seq, c_, k_, ep_ in lost_destroy if a_ == actor and ep_ == epoch}
        sent = [s for s in sent if float(s['wall']) < cutoff and (actor, epoch, s['seq']) not in rejected and s not in dropped_by_engine and s['seq'] not in lost]
        for proc in procs:
            if proc == sender or actor not in seen_actor[proc] or actor in never_played[proc]:
                continue  # an actor that never began play there (still loading the map) shows nothing to replay
            snap = snapshots[proc].get(actor)
            joined = first_seen[proc].get(actor, 0.0)

            def covered(crumb):
                # Sent before this process had the actor, or older than the snapshot it started from.
                if float(crumb['wall']) < joined:
                    return True
                if snap and (int(epoch) < int(snap[0]) or (int(epoch) == int(snap[0]) and int(crumb['seq']) <= snap[1])):
                    return True
                return False

            def recovered(seq):
                # Lost in a relay gap and recovered from the server snapshot (state, not the events).
                return any(a == actor and (int(ep) > int(epoch) or (ep == epoch and int(seq) <= upto)) for a, ep, upto in resyncs[proc])
            expected = [s for s in sent if not covered(s) and (actor, epoch, s['seq']) not in superseded[proc]]
            got = applies[proc].get((actor, epoch), [])
            got_by_seq = {a['seq']: a for a in got}
            missing = [s['seq'] for s in expected if s['seq'] not in got_by_seq and not recovered(s['seq'])]
            if missing:
                problems.append(f'{proc}: actor {actor} epoch {epoch}: {len(missing)} crumbs from {sender} not applied (first seqs {missing[:5]})')
            order = [int(a['seq']) for a in got]
            if order != sorted(order):
                problems.append(f'{proc}: actor {actor} epoch {epoch}: apply order differs from send order')
            for s in expected:
                a = got_by_seq.get(s['seq'])
                if not a:
                    continue
                checked += 1
                if a.get('kind') != s.get('kind') or a.get('cap') != s.get('cap'):
                    problems.append(f'{proc}: actor {actor} seq {s["seq"]}: kind/cap {a.get("kind")}/{a.get("cap")} != {s.get("kind")}/{s.get("cap")}')
                latency[proc].append((float(a['wall']) - float(s['wall'])) * 1000.0)

    summary = {'run': run, 'processes': list(procs), 'crumbs_sent': sum(len(v) for v in sends.values()),
               'applies_checked': checked, 'rejected': len(rejected), 'engine_dropped_at_handover': len(summary_engine_drops), 'problems': problems, 'latency_ms': {}, 'stats': {}}
    for proc, values in latency.items():
        summary['latency_ms'][proc] = {'n': len(values), 'p50': round(pct(values, 0.5), 2), 'p95': round(pct(values, 0.95), 2),
                                       'max': round(max(values), 2), 'mean': round(statistics.fmean(values), 2)}
    for proc in procs:
        s = stats.get(proc, {})
        f = finals.get(proc, {})
        summary['stats'][proc] = {k: s.get(k) for k in ('avg_ms', 'win_max_ms', 'sent', 'recv', 'applied', 'rejected', 'stale', 'maxq', 'in_Bps', 'out_Bps', 'netcomps')}
        summary['stats'][proc]['final_avg_ms'] = f.get('avg_ms')
        summary['stats'][proc]['final_max_ms'] = f.get('max_ms')
        summary['stats'][proc]['frames'] = f.get('frames') or s.get('frames')
        summary['stats'][proc]['snapshots'] = len(snapshots[proc])
        for k in ('batches', 'wire_bits', 'relay_fan_bits', 'snap_upd', 'in_total', 'out_total'):
            summary['stats'][proc][k] = int(s[k]) if s.get(k) not in (None, '') else None
        a = first_stats.get(proc)
        rate = None
        if a and s.get('out_total') and float(s['wall']) > float(a['wall']) + 1.0:
            span = float(s['wall']) - float(a['wall'])
            rate = {'span_s': round(span, 1),
                    'in_Bps': round((int(s['in_total']) - int(a['in_total'])) / span),
                    'out_Bps': round((int(s['out_total']) - int(a['out_total'])) / span),
                    'wire_Bps': round((int(s['wire_bits']) - int(a['wire_bits'])) / 8 / span),
                    'relay_fan_Bps': round((int(s['relay_fan_bits']) - int(a['relay_fan_bits'])) / 8 / span),
                    'snap_upd_ps': round((int(s['snap_upd']) - int(a['snap_upd'])) / span, 2)}
        summary['stats'][proc]['rate'] = rate

    # Movement trail: distance between a remote pose and the control pose interpolated at the same control time.
    summary['pose_error_cm'] = {}
    for proc, poses in rem_poses.items():
        errors = []
        stale = 0
        for actor, epoch, t, x, y, z in poses:
            track = ctl_poses.get((actor, epoch))
            if not track:
                continue
            if t < track[0][0] - 0.5 or t > track[-1][0] + 0.5:
                stale += 1  # played back on a clock that does not belong to this epoch's control side
                continue
            if t < track[0][0] or t > track[-1][0]:
                continue
            lo, hi = 0, len(track) - 1
            while hi - lo > 1:
                mid = (lo + hi) // 2
                if track[mid][0] <= t:
                    lo = mid
                else:
                    hi = mid
            a, b = track[lo], track[hi]
            alpha = 0.0 if b[0] == a[0] else (t - a[0]) / (b[0] - a[0])
            px, py, pz = (a[i] + (b[i] - a[i]) * alpha for i in (1, 2, 3))
            errors.append(((x - px) ** 2 + (y - py) ** 2 + (z - pz) ** 2) ** 0.5)
        if errors:
            summary['pose_error_cm'][proc] = {'n': len(errors), 'p50': round(pct(errors, 0.5), 2), 'p95': round(pct(errors, 0.95), 2), 'max': round(max(errors), 2), 'stale': stale}
            if pct(errors, 0.95) > 50.0:
                problems.append(f'{proc}: movement trail p95 pose error {pct(errors, 0.95):.1f} cm')
        if stale > max(5, 0.05 * (len(errors) + stale)):
            problems.append(f'{proc}: {stale} remote poses played on a clock outside their epoch (frozen/stale trail)')
    # Server view of client pawns: distance to the closest control sample of the previous 300 ms (one-way delay).
    server_err = []
    for actor, poses in srv_poses.items():
        track = ctl_wall.get(actor, [])
        for w, x, y, z in poses:
            near = [((x - a) ** 2 + (y - b) ** 2 + (z - c) ** 2) ** 0.5 for t, a, b, c in track if w - 0.3 <= t <= w]
            if near:
                server_err.append(min(near))
    if server_err:
        err = {'n': len(server_err), 'p50': round(pct(server_err, 0.5), 2), 'p95': round(pct(server_err, 0.95), 2), 'max': round(max(server_err), 2)}
        summary['server_pose_error_cm'] = err
        print(f"  server view of client pawns: n={err['n']} p50={err['p50']}cm p95={err['p95']}cm max={err['max']}cm")
        if err['p50'] > 50.0:
            problems.append('server view of client-controlled pawns is far from the control side (ServerMove not flowing?)')
    if checked == 0:
        problems.append('no crumb was checked (bot inactive or no connection?)')
    # Unsent state crumbs of an actor being destroyed are moot (it disappears everywhere); an unsent event is lost.
    for proc, actor, seq, cap, kind, ep in [l for l in lost_destroy if l[4] == 'E'][:5]:
        problems.append(f'{proc}: actor {actor} destroyed with unsent event seq {seq} ({cap}): use DestroyOwnerAfterCrumbs()')

    # Converged state after quiesce: every process that has an actor must agree on its crumb state.
    state_checked = 0
    for actor, per_proc in states.items():
        if len(per_proc) < 2:
            continue
        state_checked += 1
        views = {(v[0], v[1]) for v in per_proc.values()}
        if len(views) > 1:
            detail = '; '.join(f'{p}{"*" if v[4] == "1" else ""}: active={v[0]} blocks={v[1]}' for p, v in sorted(per_proc.items()))
            problems.append(f'actor {actor}: crumb state differs after quiesce ({detail})')
        for p, v in per_proc.items():
            if v[3]:
                problems.append(f'{p}: actor {actor} still waiting for a resync after quiesce')
    summary['state_actors_checked'] = state_checked
    summary['reconciles'] = dict(reconciles)
    summary['gaps'] = dict(gaps)
    if states and state_checked == 0:
        problems.append('state dump present but no actor seen by two processes')
    with open(os.path.join(run, 'summary.json'), 'w', encoding='utf-8') as handle:
        json.dump(summary, handle, indent=2)

    print(f"processes: {', '.join(procs)}")
    print(f"crumbs sent: {summary['crumbs_sent']}, applies checked: {checked}, rejected: {len(rejected)}, dropped at handover: {len(summary_engine_drops)}, "
          f"states checked: {state_checked}, reconciles: {sum(reconciles.values())}, gaps: {sum(gaps.values())}")
    for proc, lat in summary['latency_ms'].items():
        print(f"  latency {proc:9s} n={lat['n']:5d} p50={lat['p50']:7.2f}ms p95={lat['p95']:7.2f}ms max={lat['max']:7.2f}ms")
    for proc, s in summary['stats'].items():
        print(f"  stats   {proc:9s} sched avg={s['final_avg_ms'] or s['avg_ms']}ms max={s['final_max_ms'] or s['win_max_ms']}ms "
              f"frames={s['frames']} in={s['in_Bps']}B/s out={s['out_Bps']}B/s maxq={s['maxq']} snapshots={s['snapshots']}")
        r = s.get('rate')
        if r:
            bits = s['wire_bits'] or 0
            batches = s['batches'] or 0
            print(f"  traffic {proc:9s} over {r['span_s']}s: in={r['in_Bps']}B/s out={r['out_Bps']}B/s crumb_wire={r['wire_Bps']}B/s "
                  f"relay_fanout={r['relay_fan_Bps']}B/s snapshot_updates={r['snap_upd_ps']}/s bits/batch={bits / batches if batches else 0:.1f}")
    for proc, err in summary['pose_error_cm'].items():
        print(f"  trail   {proc:9s} pose error n={err['n']} p50={err['p50']}cm p95={err['p95']}cm max={err['max']}cm stale={err['stale']}")
    for p in problems[:30]:
        print('  PROBLEM', p)
    print('RESULT', 'OK' if not problems else f'FAIL ({len(problems)} problems)')
    return 0 if not problems else 1


if __name__ == '__main__':
    sys.exit(main(sys.argv[1]))
