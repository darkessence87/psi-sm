
#pragma once

#include <cstddef>
#include <deque>
#include <functional>
#include <iterator>
#include <memory>
#include <mutex>
#include <optional>
#include <utility>
#include <vector>

#ifdef PSI_LOGGER
#include "psi/logger/Logger.h"
#else
#include <iostream>
#include <sstream>
#define LOG_TRACE_STATIC(x)                                                                                            \
    do {                                                                                                               \
        std::ostringstream os;                                                                                         \
        os << x;                                                                                                       \
        std::cout << os.str() << std::endl;                                                                            \
    } while (0)
#define LOG_TRACE(x) LOG_TRACE_STATIC(x)
#endif

/// @brief Writes the line about a transition: a TRACE record of psi-logger, or a line in std::cout
/// without it. It is the most expensive part of a transition. A program that does not need the line
/// defines PSI_SM_TRACE(x) as empty before this header (or as its own way of writing it).
#ifndef PSI_SM_TRACE
#define PSI_SM_TRACE(x) LOG_TRACE(x)
#endif

/// @brief How deep the processing of the queue may be called from the reactions it runs itself (see
/// BaseContext::process_queue()); not less than 1.
#ifndef PSI_SM_MAX_NESTED_PASSES
#define PSI_SM_MAX_NESTED_PASSES 32
#endif

#include "BaseState.h"
#include "ProcessResult.h"

namespace psi::sm {

/**
 * @brief BaseContext class is a thread-safe state machine.
 * The concept is:
 * - only one state BaseState<IState> exists at any time
 * - events can be anything fast copyable
 * - posted events are always processed before deferred events
 * - deferred events are re-processed only after state is changed
 * - IState is a state interface with at least one 'ProcessResult react(const T &event)' method:
 *      virtual ProcessResult react(const EvExample&) { return ProcessResult::UnconsumedEvent; }
 * 
 * @todo requires small optimizations in events passing through sequences
 * 
 */
template <typename IState>
class BaseContext
{
public:
    virtual ~BaseContext() = default;

    /// @brief In fact this is a type of functions which are processed by queue. These will capture events to be processed later.
    using Func = std::function<ProcessResult()>;

    /// @brief Short alias to base state type.
    using IBaseState = BaseState<IState>;

    /**
     * @brief Processes event in accordence with current state.
     * 
     * @tparam T type of event
     * @param ev evnt object
     */
    template <typename T>
    void process_event(const T &ev)
    {
        std::lock_guard<std::recursive_mutex> lock(m_mutex);

        auto rs = process_event_impl(ev);

        switch (rs) {
        case ProcessResult::UnknownState:
            // LOG_TRACE("Unknown state");
            break;

        case ProcessResult::UnknownContext:
            // LOG_TRACE("Unknown context");
            break;

        case ProcessResult::DeferredEvent:
            // 'ev = ev': a plain copy capture of a const reference is a const member, which is
            // copied once more (not moved) when the function object takes the lambda in
            m_deferred.emplace_back([this, ev = ev]() {
                // LOG_TRACE("[" << m_state->name() << "] process deferred " << tools::objName(ev) << ". Queue size: " << queueSize());
                return process_event_impl(ev);
            });
            // LOG_TRACE("[" << m_state->name() << "] defer " << tools::objName(ev) << ". Queue size: " << queueSize());
            break;

        case ProcessResult::TransitState:
            // LOG_TRACE("[" << m_state->name() << "] end transit by " << tools::objName(ev) << ". Queue size: " << queueSize());
            process_queue();
            break;

        case ProcessResult::PostedEvent:
            m_posted.emplace_back([this, ev = ev]() {
                // LOG_TRACE("[" << m_state->name() << "] process posted " << tools::objName(ev) << ". Queue size: " << queueSize());
                return process_event_impl(ev);
            });
            // LOG_TRACE("[" << m_state->name() << "] posted " << tools::objName(ev) << ". Queue size: " << queueSize());
            process_queue();
            break;

        case ProcessResult::UnconsumedEvent:
            // LOG_TRACE("[" << m_state->name() << "] unconsumed " << tools::objName(ev) << ". Queue size: " << queueSize());
            break;

        case ProcessResult::DiscardedEvent:
            // LOG_TRACE("[" << m_state->name() << "] discarded " << tools::objName(ev) << ". Queue size: " << queueSize());
            break;
        }
    }

    /**
     * @brief Posts event to be processed with high priority.
     * Operation is thread-safe.
     * 
     * @tparam T type of event
     * @param ev event object
     */
    template <typename T>
    void post_event(const T &ev)
    {
        std::lock_guard<std::recursive_mutex> lock(m_mutex);

        m_posted.emplace_back([this, ev = ev]() {
            // LOG_TRACE("[" << m_state->name() << "] process posted " << tools::objName(ev) << ". Queue size: " << queueSize());
            return process_event_impl(ev);
        });
        // LOG_TRACE("[" << m_state->name() << "] post " << tools::objName(ev) << ". Queue size: " << queueSize());
    }

    /**
     * @brief Performs transition from old state (if exists) to new state.
     * Operation is thread-safe.
     * 
     * @tparam NextState type of new state
     */
    template <typename NextState>
    void transit()
    {
        std::lock_guard<std::recursive_mutex> lock(m_mutex);

        transit_impl<NextState>();
        process_queue();
    }

    /**
     * @brief Returns pointer to current state if it exists.
     * 
     * @return std::optional<IState *> 
     */
    std::optional<IState *> currentState() const
    {
        return m_state ? std::make_optional<IState *>(m_state.get()) : std::nullopt;
    }

protected:
    /**
     * @brief Performs transition from old state (if exists) to new state.
     * 
     * @tparam NewState type of new state
     */
    template <typename NewState>
    void transit_impl()
    {
        IBaseState *st = new NewState();
        st->m_context = this;

        // the names are only read here: no copies of them
        if (m_state) {
            PSI_SM_TRACE("[" << m_state->name() << "] => [" << st->name() << "] transition");
        } else {
            PSI_SM_TRACE("[" << st->name() << "] Initialize state");
        }

        m_state.reset(st);
    }

    /**
     * @brief Sends event to current state
     * 
     * @tparam EventType event type to be reacted by state
     * @param ev event object
     * @return ProcessResult result of state's reaction on event
     */
    template <typename EventType>
    ProcessResult process_event_impl(const EventType &ev)
    {
        // if (m_state) {
        //     LOG_TRACE("[" << m_state->name() << "] react " << tools::objName(ev) << ". Queue size: " << queueSize());
        // }
        return m_state ? m_state->react(ev) : ProcessResult::UnknownState;
    }

    /**
     * @brief Prioritizes and processing events created during state's reaction on event.
     * Posted events are processed first, then deferred.
     * Any posted event or state change re-starts the processing.
     * Deferred events are processed only once per cycle in a context of single state.
     *
     * A call made while the queue is being processed (a queued event makes a transition, and the
     * transition asks for the queue) is processed inside the first one, as deep as
     * MAX_NESTED_PASSES. Deeper than that it is not started: it is counted, and takes place as
     * soon as the reaction that made it returns, before the result of that reaction is looked at.
     * For a reaction that ends with its transition this gives the same order as a nested call,
     * without its depth: thousands of queued events that each make a transition used to overflow
     * the stack.
     */
    virtual void process_queue()
    {
        // LOG_TRACE("m_posted: " << m_posted.size() << ", m_deferred: " << m_deferred.size()
        //                        << ", m_queue: " << m_queue.size());

        if (m_nestedPasses >= MAX_NESTED_PASSES) {
            ++m_pendingPasses; // too deep to go into: done when the reaction that asked returns
            return;
        }

        if (m_posted.empty() && m_deferred.empty() && m_queue.empty()) {
            return; // the usual case: a transition with nothing queued
        }

        // Leaves this level of processing; if a reaction throws, the events it put aside are dropped.
        struct Processing {
            explicit Processing(BaseContext &context)
                : m_context(context)
                , m_base(context.m_suspended.size())
            {
                ++m_context.m_nestedPasses;
            }
            ~Processing()
            {
                --m_context.m_nestedPasses;
                m_context.m_pendingPasses = 0;
                auto &suspended = m_context.m_suspended;
                suspended.erase(suspended.begin() + static_cast<std::ptrdiff_t>(m_base), suspended.end());
            }
            BaseContext &m_context;
            const size_t m_base; // the events put aside by this level are above it
        } processing(*this);

        // One pass: the queue is put together and its events are processed until it is empty or one
        // of them changes the state (then the next pass starts). An event whose reaction asked for
        // the queue is put aside with its result: the passes it asked for come first.
        bool startPass = true;
        while (true) {
            if (startPass) {
                collect_queue();
                startPass = false;
            }

            if (!m_queue.empty()) {
                auto fn = std::move(m_queue.front());
                m_queue.pop_front();

                m_pendingPasses = 0;
                const auto rs = fn();
                if (m_pendingPasses > 0) {
                    m_suspended.push_back(Suspended {std::move(fn), rs, m_pendingPasses - 1});
                    startPass = true;
                    continue;
                }

                startPass = apply_result(rs, fn);
                continue;
            }

            // the pass is over
            if (m_suspended.size() == processing.m_base) {
                break;
            }
            auto &top = m_suspended.back();
            if (top.passes > 0) {
                --top.passes;
                startPass = true;
                continue;
            }
            auto suspended = std::move(top);
            m_suspended.pop_back();
            startPass = apply_result(suspended.rs, suspended.fn);
        }
    }

    /**
     * @brief Puts the queue together: the posted events, what was left in it, the deferred events.
     */
    void collect_queue()
    {
        if (m_queue.empty() && m_posted.empty()) {
            // only deferred events: the queues change places, nothing is moved or allocated
            m_queue.swap(m_deferred);
        } else if (m_queue.empty() && m_deferred.empty()) {
            m_queue.swap(m_posted);
        } else {
            // Moved, not copied: each queued Func holds a copy of its event, so copying the queues
            // copied every pending event (a heap allocation each, for events with strings etc.).
            m_queue.insert(m_queue.begin(), std::make_move_iterator(m_posted.begin()), std::make_move_iterator(m_posted.end()));
            drain(m_posted);

            m_queue.insert(m_queue.end(), std::make_move_iterator(m_deferred.begin()), std::make_move_iterator(m_deferred.end()));
            drain(m_deferred);
        }
    }

    /**
     * @brief Does what the reaction of a queued event asked for.
     *
     * @param rs result of the reaction
     * @param fn the queued event, moved to the queue it has to wait in
     * @return true if the queue has to be put together and processed anew
     */
    bool apply_result(ProcessResult rs, Func &fn)
    {
        switch (rs) {
        case ProcessResult::DeferredEvent:
            m_deferred.emplace_back(std::move(fn));
            // LOG_TRACE("[" << m_state->name() << "] re-defer event. Queue size: " << queueSize());
            return false;

        case ProcessResult::TransitState:
            return true;

        case ProcessResult::PostedEvent:
            m_posted.emplace_back(std::move(fn));
            // LOG_TRACE("[" << m_state->name() << "] post event. Queue size: " << queueSize());
            return true;

        case ProcessResult::DiscardedEvent:
            // LOG_TRACE("[" << m_state->name() << "] discard event. Queue size: " << queueSize());
            return false;

        case ProcessResult::UnknownState:
        case ProcessResult::UnknownContext:
        case ProcessResult::UnconsumedEvent:
            return false;
        }
        return false;
    }

    size_t queueSize() const
    {
        return m_deferred.size() + m_posted.size() + m_queue.size();
    }

    /// @brief Empties a queue of moved-from entries. Unlike clear() it keeps the memory of the
    /// queue where the library allows that, so the next events do not allocate it again.
    static void drain(std::deque<Func> &queue)
    {
        while (!queue.empty()) {
            queue.pop_back();
        }
    }

protected:
    /// @brief recursive mutex is used because state may also call context's methods during event processing
    std::recursive_mutex m_mutex;

    /// @brief state's lifetime is limited and managed by context
    std::unique_ptr<IState> m_state;

    /// @brief queue of posted events, is processed with highest priority
    std::deque<Func> m_posted;

    /// @brief queue of deferred events, is processed with lowest priority
    std::deque<Func> m_deferred;

    /// @brief main processing events queue
    std::deque<Func> m_queue;

private:
    /// @brief A queued event whose reaction asked for the queue to be processed.
    struct Suspended {
        Func fn;          ///< the event
        ProcessResult rs; ///< what its reaction returned
        size_t passes;    ///< how many more times it asked
    };

    /// @brief How deep process_queue() may be called from the reactions it runs itself. Deeper calls
    /// are put off until the reaction returns (see process_queue()).
    static constexpr size_t MAX_NESTED_PASSES = PSI_SM_MAX_NESTED_PASSES;

    /// @brief how many calls of process_queue() are running, one inside the other
    size_t m_nestedPasses = 0;

    /// @brief calls of process_queue() that were put off by the reaction that is running
    size_t m_pendingPasses = 0;

    /// @brief events put aside until the passes their reactions asked for are over
    std::vector<Suspended> m_suspended;

    // BaseContext(const BaseContext &) = delete;
    BaseContext &operator=(const BaseContext &) = delete;
};

} // namespace psi::sm
