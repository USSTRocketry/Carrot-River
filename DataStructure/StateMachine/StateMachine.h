#pragma once

/**
 * @file StateMachine.h
 * @brief Includes both state machines. Include the one you use directly instead:
 *   - NodeMachine.h: states are structs in one std::variant, no allocation.
 *   - DynamicStateMachine.h: states behind IDynamicState pointers, owned or not.
 */

#include "DynamicStateMachine.h"
#include "NodeMachine.h"
