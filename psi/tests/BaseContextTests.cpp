#include "psi/test/TestHelper.h"
#include "psi/test/psi_mock.h"

#include "psi/sm/BaseContext.h"
#include "psi/sm/BaseState.h"

#include <deque>
#include <string>
#include <vector>

using namespace psi::sm;
using namespace psi::test;

namespace {

struct EvTest {
    int id = 0;
};

struct ITestState {
    virtual ~ITestState() = default;

    virtual const std::string &name() const = 0;

    virtual ProcessResult react(const EvTest &) = 0;
};

/// State whose reactions are scripted by the test: react() returns the queued results in order
/// (UnconsumedEvent once they run out) and records the ids of the events it got.
template <const char *Name>
struct ScriptedState : BaseState<ITestState> {
    ScriptedState()
        : BaseState<ITestState>(Name)
    {
    }

    ProcessResult react(const EvTest &ev) override
    {
        reacted.push_back(ev.id);
        if (results.empty()) {
            return ProcessResult::UnconsumedEvent;
        }
        const auto rs = results.front();
        results.pop_front();
        return rs;
    }

    std::deque<ProcessResult> results;
    std::vector<int> reacted;
};

constexpr char STATE1[] = "TestState1";
constexpr char STATE2[] = "TestState2";
using TestState1 = ScriptedState<STATE1>;
using TestState2 = ScriptedState<STATE2>;

/// Defers every event (a state is created inside transit(), so it cannot be scripted beforehand).
struct DeferringState : BaseState<ITestState> {
    DeferringState()
        : BaseState<ITestState>("DeferringState")
    {
    }

    ProcessResult react(const EvTest &ev) override
    {
        reacted.push_back(ev.id);
        return defer_event();
    }

    std::vector<int> reacted;
};

/// Context whose process_queue() only counts calls (what the gmock tests expected with
/// EXPECT_CALL(context, process_queue())), and which exposes its queues.
struct CountingContext : BaseContext<ITestState> {
    void process_queue() override
    {
        ++processQueueCalls;
    }

    const std::deque<Func> &deferred() const
    {
        return m_deferred;
    }

    const std::deque<Func> &posted() const
    {
        return m_posted;
    }

    int processQueueCalls = 0;
};

template <typename State>
State &currentAs(BaseContext<ITestState> &context)
{
    return dynamic_cast<State &>(*context.currentState().value());
}

} // namespace

TEST(BaseContextTests, process_event)
{
    CountingContext context;

    // case 1. state not exists: nothing happens
    EXPECT_FALSE(context.currentState().has_value());
    context.process_event(EvTest {1});
    EXPECT_EQ(context.processQueueCalls, 0);

    // case 2. state exists
    context.transit<TestState1>();
    EXPECT_EQ(context.processQueueCalls, 1);
    ASSERT_TRUE(context.currentState().has_value());
    auto &state = currentAs<TestState1>(context);

    // case 2.1. react result: DeferredEvent -> kept in the deferred queue, re-run later
    state.results = {ProcessResult::DeferredEvent, ProcessResult::UnconsumedEvent};
    context.process_event(EvTest {21});
    EXPECT_EQ(context.deferred().size(), size_t(1));
    EXPECT_EQ(context.processQueueCalls, 1);
    context.deferred().front()();
    EXPECT_EQ(state.reacted, std::vector<int> {21, 21});

    // case 2.2. react result: TransitState -> the queue is processed
    state.reacted.clear();
    state.results = {ProcessResult::TransitState};
    context.process_event(EvTest {22});
    EXPECT_EQ(context.processQueueCalls, 2);
    EXPECT_EQ(state.reacted, std::vector<int> {22});

    // case 2.3. react result: PostedEvent -> kept in the posted queue and the queue is processed
    state.reacted.clear();
    state.results = {ProcessResult::PostedEvent, ProcessResult::UnconsumedEvent};
    context.process_event(EvTest {23});
    EXPECT_EQ(context.processQueueCalls, 3);
    EXPECT_EQ(context.posted().size(), size_t(1));
    context.posted().front()();
    EXPECT_EQ(state.reacted, std::vector<int> {23, 23});

    // case 2.4. react result: UnconsumedEvent -> nothing queued, queue not processed
    state.reacted.clear();
    state.results = {ProcessResult::UnconsumedEvent};
    context.process_event(EvTest {24});
    EXPECT_EQ(context.processQueueCalls, 3);
    EXPECT_EQ(state.reacted, std::vector<int> {24});

    // case 2.5. react result: DiscardedEvent -> nothing queued, queue not processed
    state.reacted.clear();
    state.results = {ProcessResult::DiscardedEvent};
    context.process_event(EvTest {25});
    EXPECT_EQ(context.processQueueCalls, 3);
    EXPECT_EQ(state.reacted, std::vector<int> {25});
    EXPECT_EQ(context.deferred().size(), size_t(1));
    EXPECT_EQ(context.posted().size(), size_t(1));
}

TEST(BaseContextTests, post_event)
{
    CountingContext context;
    context.transit<TestState1>();
    EXPECT_EQ(context.processQueueCalls, 1);
    ASSERT_TRUE(context.currentState().has_value());
    auto &state = currentAs<TestState1>(context);

    // posting only queues the event: no reaction, no processing yet
    context.post_event(EvTest {7});
    EXPECT_EQ(context.posted().size(), size_t(1));
    EXPECT_TRUE(state.reacted.empty());
    EXPECT_EQ(context.processQueueCalls, 1);

    context.posted().front()();
    EXPECT_EQ(state.reacted, std::vector<int> {7});
}

TEST(BaseContextTests, transit)
{
    CountingContext context;

    // case 1. no initial state
    EXPECT_FALSE(context.currentState().has_value());
    context.transit<TestState1>();
    EXPECT_EQ(context.processQueueCalls, 1);
    ASSERT_TRUE(context.currentState().has_value());
    EXPECT_EQ(context.currentState().value()->name(), std::string("TestState1"));

    // case 2. transit old -> new state
    context.transit<TestState2>();
    EXPECT_EQ(context.processQueueCalls, 2);
    ASSERT_TRUE(context.currentState().has_value());
    EXPECT_EQ(context.currentState().value()->name(), std::string("TestState2"));
}

// The tests below use the real process_queue().

TEST(BaseContextTests, process_queue_empty)
{
    BaseContext<ITestState> context;
    context.transit<TestState1>(); // processes the (empty) queue
    EXPECT_TRUE(currentAs<TestState1>(context).reacted.empty());
}

TEST(BaseContextTests, process_queue_deferred_event_is_processed_after_transition)
{
    BaseContext<ITestState> context;
    context.transit<TestState1>();
    currentAs<TestState1>(context).results = {ProcessResult::DeferredEvent, ProcessResult::DeferredEvent};

    context.process_event(EvTest {1});
    context.process_event(EvTest {2});
    EXPECT_EQ(currentAs<TestState1>(context).reacted, (std::vector<int> {1, 2}));

    // a new state gets the deferred events, in order
    context.transit<TestState2>();
    EXPECT_EQ(currentAs<TestState2>(context).reacted, (std::vector<int> {1, 2}));
}

TEST(BaseContextTests, process_queue_redeferred_event_waits_for_next_transition)
{
    BaseContext<ITestState> context;
    context.transit<TestState1>();
    currentAs<TestState1>(context).results = {ProcessResult::DeferredEvent};
    context.process_event(EvTest {5});

    // the next state defers it again: it stays queued (tried once per pass)
    context.transit<DeferringState>();
    EXPECT_EQ(currentAs<DeferringState>(context).reacted, std::vector<int> {5});

    // the next transition hands it to the new state
    context.transit<TestState1>();
    EXPECT_EQ(currentAs<TestState1>(context).reacted, std::vector<int> {5});
}

TEST(BaseContextTests, process_queue_posted_events_before_deferred)
{
    BaseContext<ITestState> context;
    context.transit<TestState1>();
    currentAs<TestState1>(context).results = {ProcessResult::DeferredEvent};
    context.process_event(EvTest {1}); // deferred
    context.post_event(EvTest {2});    // posted

    context.transit<TestState2>();
    EXPECT_EQ(currentAs<TestState2>(context).reacted, (std::vector<int> {2, 1}));
}

TEST(BaseContextTests, process_queue_posted_result_requeues_event_after_earlier_posts)
{
    BaseContext<ITestState> context;
    context.transit<TestState1>();
    auto &state = currentAs<TestState1>(context);

    // event 3 is posted (only queued); event 4 reacts with PostedEvent: it is queued again after 3
    // and the queue is processed at once: 3, then 4 again
    state.results = {ProcessResult::PostedEvent, ProcessResult::DiscardedEvent};
    context.post_event(EvTest {3});
    context.process_event(EvTest {4});
    EXPECT_EQ(state.reacted, (std::vector<int> {4, 3, 4}));
}

TEST(BaseContextTests, process_queue_unconsumed_event_does_not_process_queue)
{
    BaseContext<ITestState> context;
    context.transit<TestState1>();
    auto &state = currentAs<TestState1>(context);

    context.post_event(EvTest {3});    // stays queued
    context.process_event(EvTest {4}); // UnconsumedEvent
    EXPECT_EQ(state.reacted, std::vector<int> {4});

    context.transit<TestState2>(); // processes the queue: the posted event now
    EXPECT_EQ(currentAs<TestState2>(context).reacted, std::vector<int> {3});
}
