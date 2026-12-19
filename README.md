# Carrot River
This is the software utility repo for all avionics software

# build the project
Build the project with `build.py`

# Glossary
- [Project name generator](#project-name-generator)
- [State machine](#state-machine)
- [Circular buffer](#circular-buffer)
- [Ring window](#ring-window)
- [Packet queue](#packet-queue)

## State machine
`bricks::StateMachine::NodeMachine<Ctx, std::variant<Nodes...>>` (`DataStructure/StateMachine/NodeMachine.h`)
is a state machine whose states are plain structs held in one `std::variant`, so nothing is allocated
and each state holds only its own data. A state handles an event `E` with
`To<Variant, A, B> On(const E&, Ctx&)` (or without the `Ctx&`): `std::nullopt` stays, a returned
state is moved to after the handler has returned, with the old state's `OnExit` and the new one's
`OnEnter` run if they exist. The handler can only return the states it names (here `A` or `B`):
any other does not compile, so the declarations show where each state can go on each event. A handler
that never moves returns `void`; one that may go anywhere can return `std::optional<Variant>`. A state
without a handler for an event ignores it. `Ctx` is data shared by all states, such as configuration
and outputs for the owner to act on. `To<>` holds the same `std::optional<Variant>` a handler could
return itself, so the check adds next to no code. Each machine usually names its sets of targets
next to its variant, such as `using ToAOrB = To<Variant, A, B>;`, so handlers read `ToAOrB On(...)`.

`Dispatch(E, Ctx)` hands the event to the current state and makes one step at most: the state it moves
to does not see the event. The machine knows nothing about time: time reaches it as events, a clock
tick or a timeout raised by the owner. `Transition(State, Ctx)` moves from outside; it also takes a
`To<>`, so a function that picks the next state names its targets once for handlers and owner. A call made
from inside the machine's own handlers, `OnEnter` or `OnExit` is refused (`Outcome::Refused`).
`Is<T>()`, `Get<T>()` and `Current()` read the current state. Not thread safe: the owner serialises calls.

`DynamicStateMachine` (`DataStructure/StateMachine/DynamicStateMachine.h`) is the heap based alternative, with
states behind `IDynamicState` pointers. `StateMachine.h` includes both.

## Circular buffer
`bricks::CircularBuffer<T, Size>` (`DataStructure/Buffer/CircularBuffer.h`) is a FIFO of at most `Size`
elements with no allocation. Items go in with `Queue()` and come out oldest first with `Dequeue()`;
`Peek()` looks at the oldest, `Discard()` drops it without copying it out, and `buffer[i]` is the
element `i` places after the oldest (`i` must be below `Size()`, it is not checked).

## Ring window
`bricks::RingWindow<T, Size>` (`DataStructure/Buffer/RingWindow.h`) is a fixed ring of exactly `Size`
elements, all always present, with a start that moves. `window[n]` is the element `n` places after
the start (offsets wrap) and `Advance(n)` moves the start without clearing anything, so the `n`
elements just passed stay readable at offsets `Size - n` and up until they are overwritten. It suits a
window over a sequence whose slots are filled out of order, such as a selective repeat receive window,
which a FIFO cannot hold. If a slot can be empty, keep a "present" flag in `T`.

## Packet queue
`bricks::PacketQueue<Depth>` (`DataStructure/Buffer/PacketQueue.h`) is a FIFO of byte packets, up to
`Depth` of at most a fixed size each. The bytes live in one block allocated in the constructor and
`Push()` copies a packet in once; `Front()` reads it in place as a span until `Pop()`. The order is
kept by a `CircularBuffer`.
