// SPDX-License-Identifier: GPL-2.0-or-later
#ifndef SUBJECT_HH
#define SUBJECT_HH

#include "Observer.hh"
#include "stl.hh"

#include <cassert>
#include <cstdint>
#include <vector>

namespace openmsx {

/**
 * Generic Gang-of-Four Subject class of the Observer pattern, templatized
 * edition.
 *
 * The optional extra template parameters 'Args' are the types of the extra
 * arguments of notify(). These get passed on to Observer<T, Args...>::update().
 * For example:
 *   class Chip : public Subject<Chip, unsigned, uint8_t> { // reg, value
 *       void write(unsigned reg, uint8_t value) { ...; notify(reg, value); }
 *   };
 */
template<typename T, typename... Args> class Subject
{
public:
	Subject(const Subject&) = delete;
	Subject(Subject&&) = delete;
	Subject& operator=(const Subject&) = delete;
	Subject& operator=(Subject&&) = delete;

	void attach(Observer<T, Args...>& observer);
	void detach(Observer<T, Args...>& observer);
	[[nodiscard]] bool anyObservers() const { return !observers.empty(); }

protected:
	Subject() = default;
	~Subject();
	void notify(Args... args) const;

private:
	enum NotifyState : uint8_t {
		IDLE,        // no notify in progress
		IN_PROGRESS, // notify in progress, no detach
		DETACH,      // notify in progress, some observer(s) have been detached
	};

	mutable std::vector<Observer<T, Args...>*> observers; // unordered
	mutable NotifyState notifyState = IDLE;
};

template<typename T, typename... Args>
Subject<T, Args...>::~Subject()
{
	assert(notifyState == IDLE);
	for (auto copy = observers; auto& o : copy) {
		o->subjectDeleted(*static_cast<const T*>(this));
	}
	assert(observers.empty());
}

template<typename T, typename... Args>
void Subject<T, Args...>::attach(Observer<T, Args...>& observer)
{
	assert(notifyState == IDLE);
	observers.push_back(&observer);
}

template<typename T, typename... Args>
void Subject<T, Args...>::detach(Observer<T, Args...>& observer)
{
	auto it = rfind_unguarded(observers, &observer);
	if (notifyState == IDLE) {
		move_pop_back(observers, it);
	} else {
		*it = nullptr; // mark for removal
		notifyState = DETACH; // schedule actual removal pass
	}
}

template<typename T, typename... Args>
void Subject<T, Args...>::notify(Args... args) const
{
	assert(notifyState == IDLE);
	notifyState = IN_PROGRESS;

	for (auto& o : observers) {
		try {
			o->update(*static_cast<const T*>(this), args...);
		} catch (...) {
			assert(false && "Observer::update() shouldn't throw");
		}
	}

	if (notifyState == DETACH) {
		std::erase(observers, nullptr);
	}
	notifyState = IDLE;
}

} // namespace openmsx

#endif
