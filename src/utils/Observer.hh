// SPDX-License-Identifier: GPL-2.0-or-later
#ifndef OBSERVER_HH
#define OBSERVER_HH

namespace openmsx {

/**
 * Generic Gang-of-Four Observer class, templatized edition.
 *
 * The optional extra template parameters 'Args' are the types of the extra
 * arguments that are passed from Subject<T, Args...>::notify() to update().
 * This allows the subject to describe what changed (rather than only
 * signaling that something changed).
 */
template<typename T, typename... Args> class Observer
{
public:
	Observer(const Observer&) = delete;
	Observer(Observer&&) = delete;
	Observer& operator=(const Observer&) = delete;
	Observer& operator=(Observer&&) = delete;

	virtual void update(const T& subject, Args... args) noexcept = 0;
	virtual void subjectDeleted(const T& /*subject*/) { /*nothing*/ }

protected:
	Observer() = default;
	~Observer() = default;
};

} // namespace openmsx

#endif
