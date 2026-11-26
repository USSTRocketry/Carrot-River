#include <gtest/gtest.h>
#include <gmock/gmock.h>
#include <optional>
#include <stdexcept>
#include <string>
#include <variant>
#include <vector>
#include "NodeMachine.h"

using namespace testing;

namespace ra::bricks::StateMachine::NodeMachineTests
{
// Events
struct Start
{
    int Value;
};
struct Tick {};
struct Stop {};
struct Boom {}; // the handler throws

// Nodes with every kind of handler, a context and lifecycle calls
struct Idle;
struct Running;
struct Done;
using Flow     = std::variant<Idle, Running, Done>;
using FlowNext = std::optional<Flow>;
struct Calls;
using FlowMachine = NodeMachine<Calls, Flow>;

struct Calls
{
    std::vector<std::string> Log;
};

struct Idle
{
    FlowNext On(const Start& E, Calls&);
    FlowNext On(const Tick&, Calls&);
    FlowNext On(const Boom&, Calls&);
    void OnEnter(Calls& C) { C.Log.push_back("enter Idle"); }
    void OnExit(Calls& C) { C.Log.push_back("exit Idle"); }
};

struct Running
{
    int Value = 0;
    int Ticks = 0;
    FlowNext On(const Tick&, Calls&);
    FlowNext On(const Start& E, Calls&);
    FlowNext On(const Stop&, Calls&);
    void OnEnter(Calls& C) { C.Log.push_back("enter Running"); }
    void OnExit(Calls& C) { C.Log.push_back("exit Running"); }
};

struct Done
{
    void OnEnter(Calls& C) { C.Log.push_back("enter Done"); }
};

FlowNext Idle::On(const Start& E, Calls&) { return Running {.Value = E.Value}; }
FlowNext Idle::On(const Tick&, Calls&) { return std::nullopt; }
FlowNext Idle::On(const Boom&, Calls&) { throw std::runtime_error("boom"); }

FlowNext Running::On(const Tick&, Calls&)
{
    ++Ticks;
    return std::nullopt;
}
FlowNext Running::On(const Start& E, Calls&) { return Running {.Value = E.Value}; }
FlowNext Running::On(const Stop&, Calls&) { return Done {}; }

// Misuse, on purpose: a context holding a pointer back to its own machine, so nodes can call into
// it. Real code must never do this (nodes only return where to go); these exist only to show that
// such a call is refused. Door and Inside knock each other back and forth, so a call that got
// through would show as the machine ending up somewhere else.
struct Knock {};
struct Door;
struct Inside;
using Rooms = std::variant<Door, Inside>;
struct Intruder;
using IntruderMachine = NodeMachine<Intruder, Rooms>;

struct Intruder
{
    IntruderMachine* Machine = nullptr;
    Outcome FromHandler      = Outcome::Stayed;
    Outcome FromEnter        = Outcome::Stayed;
};

struct Door
{
    std::optional<Rooms> On(const Knock&, Intruder& C);
};
struct Inside
{
    std::optional<Rooms> On(const Knock&, Intruder&);
    void OnEnter(Intruder& C) { C.FromEnter = C.Machine->Dispatch(Knock {}, C); }
};
std::optional<Rooms> Door::On(const Knock&, Intruder& C)
{
    C.FromHandler = C.Machine->Dispatch(Knock {}, C);
    return Inside {};
}
std::optional<Rooms> Inside::On(const Knock&, Intruder&) { return Door {}; }

// Nodes whose handlers take no context, for Settle()
struct Step {};
struct Counter
{
    int Enters = 0;
};

struct First;
struct Second;
struct Third;
using Chain = std::variant<First, Second, Third>;
struct First
{
    std::optional<Chain> On(const Step&);
    void OnEnter(Counter& K) { ++K.Enters; }
};
struct Second
{
    std::optional<Chain> On(const Step&);
    void OnEnter(Counter& K) { ++K.Enters; }
};
struct Third
{
    std::optional<Chain> On(const Step&);
    void OnEnter(Counter& K) { ++K.Enters; }
};
std::optional<Chain> First::On(const Step&) { return Second {}; }
std::optional<Chain> Second::On(const Step&) { return Third {}; }
std::optional<Chain> Third::On(const Step&) { return std::nullopt; }

struct Ping;
struct Pong;
using Cycle = std::variant<Ping, Pong>;
struct Ping
{
    std::optional<Cycle> On(const Step&);
    void OnEnter(Counter& K) { ++K.Enters; }
};
struct Pong
{
    std::optional<Cycle> On(const Step&);
    void OnEnter(Counter& K) { ++K.Enters; }
};
std::optional<Cycle> Ping::On(const Step&) { return Pong {}; }
std::optional<Cycle> Pong::On(const Step&) { return Ping {}; }

struct Again;
using Alone = std::variant<Again>;
struct Again
{
    std::optional<Alone> On(const Step&);
    void OnEnter(Counter& K) { ++K.Enters; }
};
std::optional<Alone> Again::On(const Step&) { return Again {}; }

TEST(NodeMachineTest, StartsInTheFirstNodeByDefault)
{
    FlowMachine M;
    EXPECT_TRUE(M.Is<Idle>());
    EXPECT_FALSE(M.Is<Running>());
    EXPECT_EQ(M.Get<Running>(), nullptr);
}

TEST(NodeMachineTest, StartsInTheGivenNodeWithoutRunningItsOnEnter)
{
    Calls C;
    FlowMachine M {Running {.Value = 5}};
    ASSERT_NE(M.Get<Running>(), nullptr);
    EXPECT_EQ(M.Get<Running>()->Value, 5);

    EXPECT_EQ(M.Dispatch(Stop {}, C), Outcome::Moved);
    EXPECT_THAT(C.Log, ElementsAre("exit Running", "enter Done"));
}

TEST(NodeMachineTest, DispatchMovesToTheReturnedNodeAndLeavesTheOldOneFirst)
{
    Calls C;
    FlowMachine M;
    EXPECT_EQ(M.Dispatch(Start {3}, C), Outcome::Moved);

    ASSERT_TRUE(M.Is<Running>());
    EXPECT_EQ(M.Get<Running>()->Value, 3);
    EXPECT_THAT(C.Log, ElementsAre("exit Idle", "enter Running"));
}

TEST(NodeMachineTest, NodeWithoutAHandlerForTheEventStays)
{
    Calls C;
    FlowMachine M {Done {}};
    EXPECT_EQ(M.Dispatch(Tick {}, C), Outcome::Stayed);
    EXPECT_TRUE(M.Is<Done>());
    EXPECT_TRUE(C.Log.empty());
}

TEST(NodeMachineTest, HandlerReturningNothingStaysWithoutLeavingOrEntering)
{
    Calls C;
    FlowMachine M;
    EXPECT_EQ(M.Dispatch(Tick {}, C), Outcome::Stayed);
    EXPECT_TRUE(M.Is<Idle>());
    EXPECT_TRUE(C.Log.empty());
}

TEST(NodeMachineTest, HandlerMayChangeItsOwnNodesDataWhileItStays)
{
    Calls C;
    FlowMachine M {Running {.Value = 1}};
    EXPECT_EQ(M.Dispatch(Tick {}, C), Outcome::Stayed);
    EXPECT_EQ(M.Dispatch(Tick {}, C), Outcome::Stayed);

    EXPECT_EQ(M.Get<Running>()->Ticks, 2);
    EXPECT_TRUE(C.Log.empty());
}

TEST(NodeMachineTest, ReturningANodeOfTheSameTypeLeavesAndEntersAgainWithTheNewData)
{
    Calls C;
    FlowMachine M {Running {.Value = 1}};
    M.Dispatch(Tick {}, C);

    EXPECT_EQ(M.Dispatch(Start {9}, C), Outcome::Moved);
    EXPECT_EQ(M.Get<Running>()->Value, 9);
    EXPECT_EQ(M.Get<Running>()->Ticks, 0);
    EXPECT_THAT(C.Log, ElementsAre("exit Running", "enter Running"));
}

TEST(NodeMachineTest, TransitionFromOutsideLeavesTheCurrentNodeAndEntersTheGivenOne)
{
    Calls C;
    FlowMachine M;
    EXPECT_EQ(M.Transition(Running {.Value = 4}, C), Outcome::Moved);

    EXPECT_EQ(M.Get<Running>()->Value, 4);
    EXPECT_THAT(C.Log, ElementsAre("exit Idle", "enter Running"));
}

TEST(NodeMachineTest, CallIntoTheMachineFromItsOwnHandlerIsRefused)
{
    Intruder C;
    IntruderMachine M;
    C.Machine = &M;

    EXPECT_EQ(M.Dispatch(Knock {}, C), Outcome::Moved);
    EXPECT_EQ(C.FromHandler, Outcome::Refused);
    // Inside's OnEnter calls in as well, and is refused too
    EXPECT_EQ(C.FromEnter, Outcome::Refused);
    EXPECT_TRUE(M.Is<Inside>());
}

TEST(NodeMachineTest, CallIntoTheMachineFromOnEnterIsRefused)
{
    Intruder C;
    IntruderMachine M;
    C.Machine = &M;

    EXPECT_EQ(M.Transition(Inside {}, C), Outcome::Moved);
    EXPECT_EQ(C.FromEnter, Outcome::Refused);
    EXPECT_TRUE(M.Is<Inside>());
}

TEST(NodeMachineTest, HandlerThatThrowsLeavesTheMachineInItsNodeAndUsable)
{
    Calls C;
    FlowMachine M;
    EXPECT_THROW(M.Dispatch(Boom {}, C), std::runtime_error);

    EXPECT_TRUE(M.Is<Idle>());
    EXPECT_EQ(M.Dispatch(Start {1}, C), Outcome::Moved);
}

TEST(NodeMachineTest, DispatchTakesOneStepOnly)
{
    Counter K;
    NodeMachine<Counter, Chain> M;
    EXPECT_EQ(M.Dispatch(Step {}, K), Outcome::Moved);
    EXPECT_TRUE(M.Is<Second>());
    EXPECT_EQ(K.Enters, 1);
}

TEST(NodeMachineTest, SettleFollowsTheChainUntilANodeStays)
{
    Counter K;
    NodeMachine<Counter, Chain> M;
    EXPECT_EQ(M.Settle(Step {}, K), Outcome::Moved);
    EXPECT_TRUE(M.Is<Third>());
    EXPECT_EQ(K.Enters, 2);

    EXPECT_EQ(M.Settle(Step {}, K), Outcome::Stayed);
    EXPECT_EQ(K.Enters, 2);
}

TEST(NodeMachineTest, SettleStopsACycleAfterOneStepPerNodeTypeAndStaysUsable)
{
    Counter K;
    NodeMachine<Counter, Cycle> M;
    EXPECT_EQ(M.Settle(Step {}, K), Outcome::Unsettled);
    EXPECT_EQ(K.Enters, static_cast<int>(NodeMachine<Counter, Cycle>::MaxSteps));
    EXPECT_TRUE(M.Is<Ping>());

    EXPECT_EQ(M.Dispatch(Step {}, K), Outcome::Moved);
    EXPECT_TRUE(M.Is<Pong>());
}

TEST(NodeMachineTest, SettleStopsANodeThatKeepsReturningItself)
{
    Counter K;
    NodeMachine<Counter, Alone> M;
    EXPECT_EQ(M.Settle(Step {}, K), Outcome::Unsettled);
    EXPECT_EQ(K.Enters, 1);
}
} // namespace ra::bricks::StateMachine::NodeMachineTests
