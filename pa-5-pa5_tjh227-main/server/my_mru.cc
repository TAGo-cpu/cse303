#include <deque>
#include <iostream>
#include <mutex>

#include "mru.h"

using namespace std;

/// my_mru maintains a listing of the K most recent elements that have been
/// given to it.  It can be used to produce a "top" listing of the most recently
/// accessed keys.
class my_mru : public mru_manager {

private:
  /// The maximum size the manager can hold
  size_t max_size;
  /// Deque to track the most recently used keys during runtime
  deque<string> mru_listing;
  /// Lock used for thread-safe operation in the program
  mutex lock;

public:
  /// Construct the mru_manager by specifying how many things it should track
  ///
  /// @param elements The number of elements that can be tracked
  my_mru(size_t elements) {
    /// Make sure not to exceed the total number of elements in the deque
    max_size = elements;
  }

  /// Destruct the mru_manager
  /// Empty because we do not use any new memory space for this object
  virtual ~my_mru() {}

  /// Insert an element into the mru_manager, making sure that (a) there are no
  /// duplicates, and (b) the manager holds no more than /max_size/ elements.
  ///
  /// @param elt The element to insert
  virtual void insert(const std::string &elt) {
    // Initialize the lock_guard for thread_safe insertion, simple lock_guard used for auto unlocking
    lock_guard<mutex> mru_lock(lock);

    // Check for duplicates and remove from the manager
    for (deque<string>::iterator it= mru_listing.begin(); it != mru_listing.end(); ++it) {
      if (*it == elt) {
        mru_listing.erase(it);
        break;
      }
    }

    // Now enter the new element to the top of the mru for most recently used behavior
    mru_listing.push_front(elt);

    // When mru exceeds the max_size, remove the least recently used element
    if (mru_listing.size() > max_size) {
      mru_listing.pop_back();
    }
  }

  /// Remove an instance of an element from the mru_manager.  This can leave the
  /// manager in a state where it has fewer than max_size elements in it.
  ///
  /// @param elt The element to remove
  virtual void remove(const std::string &elt) {

    //Initialize lock for thread-safe execution
    lock_guard<mutex> mru_lock(lock);

    // Iterate through the manager and remove the desired element
    for (deque<string>::iterator it= mru_listing.begin(); it != mru_listing.end(); ++it){
      if (*it == elt) {
        // Remove specific element position
        mru_listing.erase(it);
        break;
      }
    }
  }

  /// Clear the mru_manager
  virtual void clear() {
    //Initialize lock for thread-safe execution
    lock_guard<mutex> mru_lock(lock);
    //Clear out the mru
    mru_listing.clear();
  }

  /// Produce a concatenation of the top entries, in order of popularity
  ///
  /// @return A newline-separated list of values
  virtual std::string get() {

    //Initialize lock for thread-safe execution
    lock_guard<mutex> mru_lock(lock);

    //Produces a string for the entries in order of popularity
    string top_entries;
    for (auto &elt : mru_listing) {
      top_entries += elt + "\n";
    }

    // Returns the newline-separated list of values
    return top_entries;
  }
};

/// Construct the mru_manager by specifying how many things it should track
///
/// @param elements The number of elements that can be tracked in MRU fashion
///
/// @return An mru manager object
mru_manager *mru_factory(size_t elements) { return new my_mru(elements); }