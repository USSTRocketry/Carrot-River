#pragma once

#include <cstdint>
#include <optional>
#include <type_traits>
#include <utility>
#include <variant>

namespace ra::bricks::StateMachine
{
enum class Outcome : uint8_t
{
    Stayed,  // the current node kept the machine where it was
    Moved,   // the machine is in a new node
    Refused, // called from inside a handler, OnEnter or OnExit of the same machine: nothing done
};

template <typename Ctx, typename Variant>
class NodeMachine;

namespace detail
{
template <typename T, typename... Nodes>
inline constexpr bool IsOneOf = (std::is_same_v<T, Nodes> || ...);

template <typename T, typename Variant>
inline constexpr bool IsAlternative = false;
template <typename T, typename... Nodes>
inline constexpr bool IsAlternative<T, std::variant<Nodes...>> = IsOneOf<T, Nodes...>;

/** @brief False, but only once T is known: for a static_assert in a branch that must not be taken. */
template <typename T>
inline constexpr bool Never = false;
} // namespace detail

/**
 * @brief What a handler returns: std::nullopt to stay, or one of Targets to move to. Targets are
 * the only nodes the handler can move to: returning any other node does not compile.
 *
 * It holds the same std::optional<Variant> a handler could return itself, so it costs nothing: the
 * check is all in the constructor.
 *
 * @tparam Variant The machine's std::variant of nodes.
 * @tparam Targets The nodes of Variant the handler may move to.
 */
template <typename Variant, typename... Targets>
class To
{
    static_assert(sizeof...(Targets) > 0, "To<> names no target: a handler that never moves returns void");
    static_assert((detail::IsAlternative<Targets, Variant> && ...), "a target of To<> is not a node of the machine's variant");

public:
    /** @brief Stay. */
    To(std::nullopt_t) noexcept {}

    /** @brief Move to Target, which must be one of Targets. */
    template <typename T>
        requires detail::IsOneOf<std::remove_cvref_t<T>, Targets...>
    To(T&& Target) : m_Next(std::in_place, std::in_place_type<std::remove_cvref_t<T>>, std::forward<T>(Target))
    {
    }

private:
    template <typename, typename>
    friend class NodeMachine;

    std::optional<Variant> m_Next;
};

namespace detail
{
/** @brief Whether a handler's return type R is a To<> of the machine whose variant is Variant. */
template <typename R, typename Variant>
inline constexpr bool IsToOf = false;
template <typename Variant, typename... Targets>
inline constexpr bool IsToOf<To<Variant, Targets...>, Variant> = true;
} // namespace detail

/**
 * @brief A state machine whose states (nodes) are plain structs held in one std::variant.
 *
 * Each node holds only its own data. A node handles an event E with a member
 *     To<Node, A, B> On(const E&, Ctx&)    or    To<Node, A, B> On(const E&)
 * (Node is the machine's variant) and returns std::nullopt to stay, or the node to move to, which
 * must be one of the targets it names (here A or B): returning any other node does not compile. A
 * node without a handler for E ignores it. A handler may change its own node's data while it stays.
 * Returning a node of the node's own type is a transition like any other: OnExit and OnEnter both
 * run.
 *
 * A handler may also return
 *     void                  it never moves (it only changes its own node's data or Ctx)
 *     std::optional<Node>   it may move to any node of the machine
 * The targets are part of the declaration, so the nodes' declarations show the whole transition
 * graph: for each node, on each event, where it can go.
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
 * Every event is handed once, to the current node: the node it moves to does not see it. One
 * Dispatch() is one step at most, so a cycle of transitions cannot run for ever inside a call.
 *
 * The machine knows nothing about time. Time reaches it as events like any other: a clock tick
 * ("it is now T", the nodes compare it with their own deadlines) or a timeout ("your deadline has
 * passed", raised by the owner). With ticks, a chain of deadlines that have all passed takes one
 * tick per step; a node that should not wait for the next tick returns the end of the chain
 * itself.
 *
 * Calls on the machine from inside one of its own handlers, OnEnter or OnExit (through a pointer in
 * Ctx) are refused. The initial node's OnEnter does not run, as there is no Ctx at construction;
 * use Transition() to enter a node from outside.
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
 * The handlers name the variant in their return type, so declare the node types first, then the
 * variant, then the nodes, then define the handlers. A named alias next to the variant for each set
 * of targets keeps the handlers short:
 * @code
 *     struct Idle; struct Busy; struct Failed;
 *     using Mode           = std::variant<Idle, Busy, Failed>;
 *     using ToBusy         = To<Mode, Busy>;
 *     using ToIdleOrFailed = To<Mode, Idle, Failed>;
 *     struct Idle { ToBusy On(const Start&, Ctx&); };
 *     struct Busy { uint32_t SinceMs; ToIdleOrFailed On(const Tick&, Ctx&); };
 *     struct Failed {};
 *     ToBusy Idle::On(const Start& E, Ctx&) { return Busy {E.NowMs}; }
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

        return Deliver(Event, C) ? Outcome::Moved : Outcome::Stayed;
    }

    /** @brief Move to Target from outside, whatever the current node. OnExit and OnEnter run. */
    Outcome Transition(Node Target, Ctx& C)
    {
        if (m_Busy) { return Outcome::Refused; }
        BusyScope Scope {m_Busy};

        Move(std::move(Target), C);
        return Outcome::Moved;
    }

    /**
     * @brief Move from outside to the node Target holds, as a handler's result would: so a function
     * that picks the next node can name its targets once, for handlers and for the owner alike.
     * Stays if Target holds no node.
     */
    template <typename... Targets>
    Outcome Transition(To<Node, Targets...> Target, Ctx& C)
    {
        if (m_Busy) { return Outcome::Refused; }
        if (!Target.m_Next) { return Outcome::Stayed; }
        BusyScope Scope {m_Busy};

        Move(std::move(*Target.m_Next), C);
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

    /**
     * @brief Call a handler and make the transition it returns, if any: none for void, the node it
     * holds for To<Node, ...> or std::optional<Node>.
     *
     * The move is made here, straight from what the handler returned, so the node is not copied
     * once more on the way. The handler has returned by then: its node may be destroyed, as nothing
     * of it is used after the handler call.
     *
     * @tparam R What the handler returns.
     * @return True if the machine moved.
     */
    template <typename R, typename Call>
    bool Apply(Call&& Handler, Ctx& C)
    {
        if constexpr (std::is_void_v<R>)
        {
            Handler();
            return false;
        }
        else if constexpr (detail::IsToOf<R, Node>)
        {
            R Got = Handler();
            if (!Got.m_Next) { return false; }
            Move(std::move(*Got.m_Next), C);
            return true;
        }
        else if constexpr (std::is_same_v<R, Next>)
        {
            Next Got = Handler();
            if (!Got) { return false; }
            Move(std::move(*Got), C);
            return true;
        }
        else
        {
            static_assert(detail::Never<R>, "On() must return To<Node, ...> of this machine's variant, void, or std::optional of the variant");
            return false;
        }
    }

    /** @brief Hand Event to the current node and make the transition it returns. @return True if the machine moved. */
    template <typename E>
    bool Deliver(const E& Event, Ctx& C)
    {
        return std::visit(
            [&](auto& N) -> bool
            {
                if constexpr (requires { N.On(Event, C); })
                {
                    return Apply<decltype(N.On(Event, C))>([&] { return N.On(Event, C); }, C);
                }
                else if constexpr (requires { N.On(Event); })
                {
                    return Apply<decltype(N.On(Event))>([&] { return N.On(Event); }, C);
                }
                else
                {
                    // A handler that cannot take a const event would be skipped without a word
                    using N_t = std::remove_cvref_t<decltype(N)>;
                    static_assert(!requires(N_t& Nd, E& Ev, Ctx& Cx) { Nd.On(Ev, Cx); } &&
                                      !requires(N_t& Nd, E& Ev) { Nd.On(Ev); },
                                  "On() takes its event by non-const reference, so it is never called: take it by const reference");
                    return false;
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

    void Move(Node&& Target, Ctx& C)
    {
        // A machine none of whose nodes has the hook does not visit for it: smaller code
        if constexpr ((HasExit<Nodes>() || ...)) { std::visit([&](auto& Old) { Exit(Old, C); }, m_Node); }
        m_Node = std::move(Target);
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
