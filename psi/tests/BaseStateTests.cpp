#include "psi/test/TestHelper.h"
#include "psi/test/psi_mock.h"

#include "psi/sm/BaseContext.h"
#include "psi/sm/BaseState.h"

#include <deque>
#include <sstream>
#include <string>
#include <utility>

using namespace psi::sm;
using namespace psi::test;

namespace {

struct EvTestDiscard {
};

struct EvTestDefer {
};

struct ITestState {
    virtual ~ITestState() = default;

    virtual const std::string &name() const = 0;

    virtual ProcessResult react(const EvTestDiscard &) = 0;
    virtual ProcessResult react(const EvTestDefer &) = 0;
};

struct TestContext : BaseContext<ITestState> {
    const std::deque<Func> &posted()
    {
        return m_posted;
    }
};

struct TestState : BaseState<ITestState> {
    TestState()
        : BaseState<ITestState>("TestState")
    {
    }

    ProcessResult react(const EvTestDiscard &) override
    {
        return discard_event();
    }

    ProcessResult react(const EvTestDefer &) override
    {
        return defer_event();
    }

    template <typename T>
    void post_event(const T &ev)
    {
        BaseState<ITestState>::post_event(ev);
    }

    template <typename NextState>
    ProcessResult transit(bool postEvent = false)
    {
        return BaseState<ITestState>::transit<NextState>(postEvent);
    }
};

struct AnotherState : BaseState<ITestState> {
    AnotherState()
        : BaseState<ITestState>("AnotherState")
    {
    }

    ProcessResult react(const EvTestDiscard &) override
    {
        return discard_event();
    }

    ProcessResult react(const EvTestDefer &) override
    {
        return defer_event();
    }

    template <typename NextState>
    ProcessResult transit(bool postEvent = false)
    {
        return BaseState<ITestState>::transit<NextState>(postEvent);
    }
};

} // namespace

TEST(BaseStateTests, name)
{
    TestState state;
    EXPECT_EQ(state.name(), std::string("TestState"));
}

TEST(BaseStateTests, transit)
{
    TestContext context;
    context.transit<TestState>();

    // case 1. postEvent = false (default)
    ASSERT_TRUE(context.currentState().has_value());
    EXPECT_EQ(context.currentState().value()->name(), std::string("TestState"));

    TestState &state = dynamic_cast<TestState &>(*context.currentState().value());
    EXPECT_TRUE(state.transit<AnotherState>() == ProcessResult::TransitState);

    ASSERT_TRUE(context.currentState().has_value());
    EXPECT_EQ(context.currentState().value()->name(), std::string("AnotherState"));

    // case 2. postEvent = true
    AnotherState &another = dynamic_cast<AnotherState &>(*context.currentState().value());
    EXPECT_TRUE(another.transit<TestState>(true) == ProcessResult::PostedEvent);

    ASSERT_TRUE(context.currentState().has_value());
    EXPECT_EQ(context.currentState().value()->name(), std::string("TestState"));
}

TEST(BaseStateTests, transit_without_context)
{
    // a state not created by a context has nowhere to transit
    TestState state;
    EXPECT_TRUE(state.transit<AnotherState>() == ProcessResult::UnknownContext);
}

TEST(BaseStateTests, discard_event)
{
    TestState state;
    EXPECT_TRUE(state.react(EvTestDiscard {}) == ProcessResult::DiscardedEvent);
}

TEST(BaseStateTests, defer_event)
{
    TestState state;
    EXPECT_TRUE(state.react(EvTestDefer {}) == ProcessResult::DeferredEvent);
}

TEST(BaseStateTests, post_event)
{
    TestContext context;
    context.transit<TestState>();
    EXPECT_TRUE(context.posted().empty());

    TestState &state = dynamic_cast<TestState &>(*context.currentState().value());
    state.post_event(EvTestDiscard {});

    EXPECT_FALSE(context.posted().empty());
}

TEST(BaseStateTests, post_event_without_context_does_nothing)
{
    TestState state; // not created by a context
    state.post_event(EvTestDiscard {}); // must not crash; there is no queue to post to
    EXPECT_EQ(state.name(), std::string("TestState"));
}

TEST(BaseStateTests, process_result_prints_its_name)
{
    const std::pair<ProcessResult, const char *> expected[] = {
        {ProcessResult::UnknownContext, "UnknownContext"},
        {ProcessResult::UnknownState, "UnknownState"},
        {ProcessResult::UnconsumedEvent, "UnconsumedEvent"},
        {ProcessResult::DeferredEvent, "DeferredEvent"},
        {ProcessResult::DiscardedEvent, "DiscardedEvent"},
        {ProcessResult::PostedEvent, "PostedEvent"},
        {ProcessResult::TransitState, "TransitState"},
    };
    for (const auto &[rs, name] : expected) {
        std::ostringstream os;
        os << rs;
        EXPECT_EQ(os.str(), std::string("ProcessResult::") + name + "\n");
    }
}
