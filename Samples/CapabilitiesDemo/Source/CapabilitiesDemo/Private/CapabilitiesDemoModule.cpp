// Copyright (c) 2026 Aleksandr Kardakov. Licensed under the MIT License. See LICENSE.

#include "CapDemoLog.h"
#include "CapDemoTags.h"
#include "Modules/ModuleManager.h"

IMPLEMENT_MODULE(FDefaultModuleImpl, CapabilitiesDemo)

DEFINE_LOG_CATEGORY(LogCapDemo);

namespace CapDemoTags
{
	UE_DEFINE_GAMEPLAY_TAG(Movement, "CapDemo.Capability.Movement");
	UE_DEFINE_GAMEPLAY_TAG(Movement_Walk, "CapDemo.Capability.Movement.Walk");
	UE_DEFINE_GAMEPLAY_TAG(Movement_Sprint, "CapDemo.Capability.Movement.Sprint");
	UE_DEFINE_GAMEPLAY_TAG(Movement_Jump, "CapDemo.Capability.Movement.Jump");
	UE_DEFINE_GAMEPLAY_TAG(Movement_Dash, "CapDemo.Capability.Movement.Dash");
	UE_DEFINE_GAMEPLAY_TAG(Action_Emote, "CapDemo.Capability.Action.Emote");
	UE_DEFINE_GAMEPLAY_TAG(Status_Stun, "CapDemo.Capability.Status.Stun");
	UE_DEFINE_GAMEPLAY_TAG(Sense_Ground, "CapDemo.Capability.Sense.Ground");

	UE_DEFINE_GAMEPLAY_TAG(State_Grounded, "CapDemo.State.Grounded");
	UE_DEFINE_GAMEPLAY_TAG(State_Sprinting, "CapDemo.State.Sprinting");
	UE_DEFINE_GAMEPLAY_TAG(State_Dashing, "CapDemo.State.Dashing");
	UE_DEFINE_GAMEPLAY_TAG(State_Stunned, "CapDemo.State.Stunned");
	UE_DEFINE_GAMEPLAY_TAG(State_Emoting, "CapDemo.State.Emoting");

	UE_DEFINE_GAMEPLAY_TAG(Input_Move, "CapDemo.Input.Move");
	UE_DEFINE_GAMEPLAY_TAG(Input_Sprint, "CapDemo.Input.Sprint");
}
