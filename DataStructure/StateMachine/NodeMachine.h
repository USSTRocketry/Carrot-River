#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <type_traits>
#include <utility>
#include <variant>

namespace ra::bricks::StateMachine
{
enum class Outcome : uint8_t
{
    Stayed,    // the current node kept the machine where it was
    Moved,     // the machine is in a new node (one or more transitions)
    Unsettled, // Settle() reached its step limit and stopped part way: the transitions form a cycle
    Refused,   // called from inside a handler, OnEnter or OnExit of the same machine: nothing done
};

template <typename Ctx, typename Variant>
class NodeMachine;

/**
 * @brief A state machine whose states (nodes) are plain structs held in one std::variant.
 *
 * Each node holds only its own data. A node handles an event E with a member
 *     std::optional<Node> On(const E&, Ctx&)    or    std::optional<Node> On(const E&)
 * and returns std::nullopt to stay, or the node to move to. A node without a handler for E ignores
 * it. A handler may change its own node's data while it stays. Returning a node of the node's own
 * type is a transition like any other: OnExit and OnEnter both run.
 *
 * Optional, with or without Ctx&:
 *     void OnEnter(Ctx&)    void OnExit(Ctx&)
 * They return void: entering or leaving a node cannot start another transition. Their effects go
 * into Ctx for the owner to act on once the call has returned.
 *
 * The machine moves to the returned node only after the handler has returned, so a node is never
 * destroyed while one of its own functions is running. Nothing is allocated: the nodes share the
 * storage of one variant.
 *
 * Calls on the machine from inside one of its own handlers, OnEnter or OnExit (through a pointer in
 * Ctx) are refused. Settle() stops after one step per node type, so a cycle of transitions cannot
 * run for ever. The initial node's OnEnter does not run, as there is no Ctx at construction; use
 * Transition() to enter a node from outside.
 *
 * Not thread safe: the owner serialises calls.
 *
 * Hierarchy is emulated, not built in: the machine is flat (no nested states, no passing an
 * unhandled event up to a parent), on purpose, while the machines that use it are small. Instead:
 *   - The On() overloads are the per-state part of a hierarchical machine's transition table: one
 *     overload for each node and event where that node does something of its own. A node with no
 *     overload for an event stays.
 *   - What a superstate would handle (an event that does the same thing from every node of a group)
 *     is done once by the owner with Transition(), not repeated as an overload in each node.
 *   - Parallel regions are separate NodeMachines side by side in the owner, which hands each
 *     event to each machine in a fixed order and combines their states.
 * Add real nesting if a machine turns up with several transitions shared by one group of nodes, or
 * groups inside groups.
 *
 * The node types name the variant in their handlers' return type, so declare them first, then the
 * variant, then define the handlers:
 * @code
 *     struct Idle; struct Busy;
 *     using Mode = std::variant<Idle, Busy>;
 *     struct Idle { std::optional<Mode> On(const Start&, Ctx&); };
 *     struct Busy { uint32_t SinceMs; std::optional<Mode> On(const Tick&, Ctx&); };
 *     std::optional<Mode> Idle::On(const Start& E, Ctx&) { return Busy {E.NowMs}; }
 *     ...
 *     NodeMachine<Ctx, Mode> Machine;
 * @endcode
 *
 * @tparam Ctx     Data shared by all nodes, handed to every handler: configuration, outputs.
 * @tparam Variant std::variant of the node types. Starts in the first one unless told otherwise.
 */
template <typename Ctx, typename... Nodes>
class NodeMachine<Ctx, std::variant<Nodes...>>
{
public:
    using Node = std::variant<Nodes...>;
    using Next = std::optional<Node>;

    /** @brief Most transitions Settle() makes in one call: one per node type. */
    static constexpr size_t MaxSteps = sizeof...(Nodes);

    static_assert(sizeof...(Nodes) > 0, "a node machine needs at least one node");
    static_assert((std::is_nothrow_move_constructible_v<Nodes> && ...),
                  "nodes must be nothrow move constructible, so the machine is never left without a node");

public:
    /** @brief Starts in the first node, default constructed. */
    NodeMachine() = default;
    /** @brief Starts in Initial. Its OnEnter does not run. */
    explicit NodeMachine(Node Initial) : m_Node(std::move(Initial)) {}

    template <typename N>
    bool Is() const
    {
        return std::holds_alternative<N>(m_Node);
    }

    /** @brief The current node if it is an N, otherwise nullptr. */
    template <typename N>
    const N* Get() const
    {
        return std::get_if<N>(&m_Node);
    }

    /** @brief The current node, for std::visit. */
    const Node& Current() const { return m_Node; }

    /**
     * @brief Hand Event to the current node and make the transition it returns, if any. One step:
     * the new node does not see Event.
     */
    template <typename E>
    Outcome Dispatch(const E& Event, Ctx& C)
    {
        static_assert((HasHandler<Nodes, E>() || ...), "no node has an On() for this event (taking it by const reference)");

        if (m_Busy) { return Outcome::Refused; }
        BusyScope Scope {m_Busy};

        Next To = Deliver(Event, C);
        if (!To) { return Outcome::Stayed; }

        Move(std::move(*To), C);
        return Outcome::Moved;
    }

    /**
     * @brief Hand Event to the current node, and again to each node it leads to, until one stays.
     * For events that only report the passing of time, where every node checks its own deadlines.
     * @return Unsettled if the machine was still moving after MaxSteps transitions. A chain that
     * enters each node type at most once always fits; one that does not is a cycle, a bug in the
     * nodes. The machine is left in the last node it entered; the handler that asked for one step
     * more has run (its changes to its own data and to Ctx stay), its transition is not made.
     */
    template <typename E>
    Outcome Settle(const E& Event, Ctx& C)
    {
        static_assert((HasHandler<Nodes, E>() || ...), "no node has an On() for this event (taking it by const reference)");

        if (m_Busy) { return Outcome::Refused; }
        BusyScope Scope {m_Busy};

        bool Moved = false;
        for (size_t Step = 0; Step <= MaxSteps; ++Step)
        {
            Next To = Deliver(Event, C);
            if (!To) { return Moved ? Outcome::Moved : Outcome::Stayed; }
            if (Step == MaxSteps) { break; }

            Move(std::move(*To), C);
            Moved = true;
        }
        return Outcome::Unsettled;
    }

    /** @brief Move to To from outside, whatever the current node. OnExit and OnEnter run. */
    Outcome Transition(Node To, Ctx& C)
    {
        if (m_Busy) { return Outcome::Refused; }
        BusyScope Scope {m_Busy};

        Move(std::move(To), C);
        return Outcome::Moved;
    }

private:
    // Clears the flag however the call ends, a handler that throws included
    struct BusyScope
    {
        bool& Flag;
        explicit BusyScope(bool& F) : Flag(F) { Flag = true; }
        ~BusyScope() { Flag = false; }
        BusyScope(const BusyScope&)            = delete;
        BusyScope& operator=(const BusyScope&) = delete;
    };

    template <typename N, typename E>
    static constexpr bool HasHandler()
    {
        return requires(N& Nd, const E& Ev, Ctx& C) { Nd.On(Ev, C); } || requires(N& Nd, const E& Ev) { Nd.On(Ev); };
    }

    template <typename E>
    Next Deliver(const E& Event, Ctx& C)
    {
        return std::visit(
            [&](auto& N) -> Next
            {
                if constexpr (requires { N.On(Event, C); })
                {
                    static_assert(std::is_same_v<decltype(N.On(Event, C)), Next>,
                                  "On() must return std::optional of the machine's variant");
                    return N.On(Event, C);
                }
                else if constexpr (requires { N.On(Event); })
                {
                    static_assert(std::is_same_v<decltype(N.On(Event)), Next>,
                                  "On() must return std::optional of the machine's variant");
                    return N.On(Event);
                }
                else
                {
                    // A handler that cannot take a const event would be skipped without a word
                    using N_t = std::remove_cvref_t<decltype(N)>;
                    static_assert(!requires(N_t& Nd, E& Ev, Ctx& Cx) { Nd.On(Ev, Cx); } &&
                                      !requires(N_t& Nd, E& Ev) { Nd.On(Ev); },
                                  "On() takes its event by non-const reference, so it is never called: take it by const reference");
                    return std::nullopt;
                }
            },
            m_Node);
    }

    template <typename N>
    static constexpr bool HasEnter()
    {
        return requires(N& Nd, Ctx& C) { Nd.OnEnter(C); } || requires(N& Nd) { Nd.OnEnter(); };
    }

    template <typename N>
    static constexpr bool HasExit()
    {
        return requires(N& Nd, Ctx& C) { Nd.OnExit(C); } || requires(N& Nd) { Nd.OnExit(); };
    }

    void Move(Node&& To, Ctx& C)
    {
        // A machine none of whose nodes has the hook does not visit for it: smaller code
        if constexpr ((HasExit<Nodes>() || ...)) { std::visit([&](auto& Old) { Exit(Old, C); }, m_Node); }
        m_Node = std::move(To);
        if constexpr ((HasEnter<Nodes>() || ...)) { std::visit([&](auto& New) { Enter(New, C); }, m_Node); }
    }

    template <typename N>
    static void Enter(N& Nd, Ctx& C)
    {
        if constexpr (requires { Nd.OnEnter(C); })
        {
            static_assert(std::is_void_v<decltype(Nd.OnEnter(C))>, "OnEnter() cannot change state: return void");
            Nd.OnEnter(C);
        }
        else if constexpr (requires { Nd.OnEnter(); })
        {
            static_assert(std::is_void_v<decltype(Nd.OnEnter())>, "OnEnter() cannot change state: return void");
            Nd.OnEnter();
        }
    }

    template <typename N>
    static void Exit(N& Nd, Ctx& C)
    {
        if constexpr (requires { Nd.OnExit(C); })
        {
            static_assert(std::is_void_v<decltype(Nd.OnExit(C))>, "OnExit() cannot change state: return void");
            Nd.OnExit(C);
        }
        else if constexpr (requires { Nd.OnExit(); })
        {
            static_assert(std::is_void_v<decltype(Nd.OnExit())>, "OnExit() cannot change state: return void");
            Nd.OnExit();
        }
    }

private:
    Node m_Node {};
    bool m_Busy = false;
};
} // namespace ra::bricks::StateMachine
