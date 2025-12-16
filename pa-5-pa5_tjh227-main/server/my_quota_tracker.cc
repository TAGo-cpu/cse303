// http://www.cplusplus.com/reference/ctime/time/ is helpful here
#include <deque>
#include <iostream>
#include <memory>
#include <ctime>
#include <mutex>

#include "quota_tracker.h"

using namespace std;

/// quota_tracker stores time-ordered information about events.  It can count
/// events within a pre-set, fixed time threshold, to decide if a new event can
/// be allowed without violating a quota.
class my_quota_tracker : public quota_tracker {

private:
  // Initialize struct constructor for deque in the quota tracker
  struct event {
    time_t when;
    size_t amnt;
    event(time_t when, size_t amnt) : when(when), amnt(amnt) {};
  };
  /// Max value to determine if a new event can be permitted
  size_t q_amnt;

  /// Time quota is allowed to be used
  double q_dur;

  /// All of the events in the quota tracker are stored as pairs
  deque<event> events;

  /// Lock implemented for thread-safe operation
  mutex q_lock;

public:
  /// Construct a tracker that limits usage to quota_amount per quota_duration
  /// seconds
  ///
  /// @param amount   The maximum amount of service
  /// @param duration The time over which the service maximum can be spread out
  my_quota_tracker(size_t amount, double duration) {
    q_amnt = amount;
    q_dur = duration;
  }
  /// Destruct a quota tracker
  /// Memory is not allocated by the object therefore there is no need for destructor
  virtual ~my_quota_tracker() {}

  /// Decide if a new event is permitted, and if so, add it.  The attempt is
  /// allowed if it could be added to events, while ensuring that the sum of
  /// amounts for all events within the duration is less than q_amnt.
  ///
  /// @param amount The amount of the new request
  ///
  /// @return false if the amount could not be added without violating the
  ///         quota, true if the amount was added while preserving the quota
  virtual bool check_add(size_t amount) {

    // Establish lock for thread-safe operation
    lock_guard<mutex> lock(q_lock);

    // Get present time
    time_t present_time = time(nullptr);

    // Goes through every event to verify incoming events are allowed
    while (!events.empty()) {

      // Obtain the time of the event
      time_t event_time = events.front().when;

      // Determine the duration of the event
      double event_length = present_time - event_time;


      // Remove the event if the duration is too long
      if (event_length > q_dur) {
        events.pop_front();
      }

      // If events are good, break to prevent an infinite loop
      else {
        break;
      }
    }

    // Calculate sum of amounts for all events currently in the quota
    size_t amount_sum = 0;
    for (auto &event : events) {
      amount_sum += event.amnt;
    }

    // Check if sum is less than q_amnt and return false because it violates quota
    if (amount_sum + amount > q_amnt) {
      return false;
    }

    // New amount is validated and entered into the deque and returns true
    events.emplace_back(present_time, amount);
    return true;
  }
};

/// Construct a tracker that limits usage to quota_amount per quota_duration
/// seconds
///
/// @param amount   The maximum amount of service
/// @param duration The time over which the service maximum can be spread out
quota_tracker *quota_factory(size_t amount, double duration) {
  return new my_quota_tracker(amount, duration);
}