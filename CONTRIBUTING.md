# Contributing

- **Questions and bugs:** open an issue on GitHub. For a bug give the plugin version, the engine version, the
  platform, the smallest capability (or pair of capabilities) that shows it, and the output of `capabilities.Dump`
  while it happens. For networking, say which `NetMode` and trust mode, listen or dedicated server, and attach the
  `-CapNetLog=` traces if you have them ([docs/networking.md](docs/networking.md#test-hooks-and-multi-process-runs)).
- **Ideas:** check [docs/roadmap.md](docs/roadmap.md) first; most directions there wait for a real case, so describe
  yours.

## Making a change

1. Read [AGENTS.md](AGENTS.md): the rules hold for people too. Only game-agnostic code enters the plugin.
2. Add a test in `Source/CapabilitiesTests/Private/` (`Capabilities.Core.*`, `Capabilities.Net.*`), and measure with
   `Capabilities.Perf` when the change is about cost.
3. Run `python3 Tools/check_plugin.py --engine <engine root>` on Unreal Engine 5.8 and 5.9, or say which one you have.
   It builds the plugin alone in a throwaway project (editor, Development, Shipping) and runs every `Capabilities.`
   test. Also run `python3 Tools/check_headers.py`.
4. Describe a visible change in [CHANGELOG.md](CHANGELOG.md), and in [docs/contract.md](docs/contract.md) or
   [docs/networking.md](docs/networking.md) when it changes behaviour.
5. In the pull request, say what you ran and what you could not check.

**Where a pull request goes.** This repository is exported from a private one, where Capabilities is developed. Pull requests
are welcome: a merged one is applied there and comes back with the next export, so its commit here may be replaced by
the export's.

Contributions are licensed under [MIT](LICENSE). There is no CLA.
