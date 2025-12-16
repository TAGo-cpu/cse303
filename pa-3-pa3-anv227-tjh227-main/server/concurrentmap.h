#include <functional>
#include <iostream>
#include <list>
#include <mutex>
#include <string>
#include <vector>

#include "map.h"

/// ConcurrentMap is a concurrent implementation of the Map interface (a
/// Key/Value store).  It is implemented as a vector of buckets, with one lock
/// per bucket.  Since the number of buckets is fixed, performance can suffer if
/// the thread count is high relative to the number of buckets.  Furthermore,
/// the asymptotic guarantees of this data structure are dependent on the
/// quality of the bucket implementation.  If a vector is used within the bucket
/// to store key/value pairs, then the guarantees will be poor if the key range
/// is large relative to the number of buckets.  If an unordered_map is used,
/// then the asymptotic guarantees should be strong.
///
/// The ConcurrentMap is templated on the Key and Value types.
///
/// This map uses std::hash to map keys to positions in the vector.  A
/// production map should use something better.
///
/// This map provides strong consistency guarantees: every operation uses
/// two-phase locking (2PL), and the lambda parameters to methods enable nesting
/// of 2PL operations across maps.
///
/// @tparam K The type of the keys in this map
/// @tparam V The type of the values in this map
template <typename K, typename V> class ConcurrentMap : public Map<K, V> {
  // Hint: The reference solution uses a vector of structs, where the struct
  // combines a mutex with a collection.  It also has a field for the number of
  // buckets.  You should think carefully about whether your vector should hold
  // those structs directly, or hold pointers to those structs.  Your decision
  // will determine if you need a real destructor or not.



private:
  struct Bucket {
    std::mutex mutex;
    std::list<std::pair<K, V>> list;
  };

  std::vector<Bucket*> map;
  size_t numBuckets = 0;;

public:
  /// Construct by specifying the number of buckets it should have
  ///
  /// @param _buckets The number of buckets
  ConcurrentMap(size_t _buckets) {
    map.reserve(_buckets);
    numBuckets = _buckets;

    //We can add a new bucket to each map entry
    for (size_t i = 0; i < _buckets; i++) {
      map.push_back(new Bucket());
    }
  }

  /// Destruct the ConcurrentMap
  virtual ~ConcurrentMap() {
    for (auto bucket : map) {
      delete bucket;
    }
    map.clear();
  }

  /// Clear the map.  This operation needs to use 2pl
  virtual void clear() {
    //Lock before clearing the map
    for (auto bucket : map) {
      bucket->mutex.lock();
    }

    //Clear and unlock only after clearing
    for (auto &bucket : map) {
      bucket->list.clear();
    }

    //Need to unlock in reverse order
    for (size_t i = map.size(); i > 0; --i) {
      //to follow 2pl we need to unlock every bucket after
      map.at(i - 1)->mutex.unlock();
    }
  }

  /// Insert the provided key/value pair only if there is no mapping for the key
  /// yet.
  ///
  /// @param key        The key to insert
  /// @param val        The value to insert
  ///
  /// @return true if the key/value was inserted, false if the key already
  ///         existed in the table
  virtual bool insert(K key, V val) {
    //Get the hash of they key and the corresponding bucket
    size_t hashVal = std::hash<K>()(key);
    size_t index = hashVal % numBuckets;

    // Lock the bucket, then we need to look through it and see if we have that key
    Bucket* bucket = map.at(index);

    //We use lock_guard so when it goes out of scope its released
    std::lock_guard<std::mutex> lock(bucket->mutex);

    for (auto &pair : bucket->list) {
      if (pair.first == key) {
        //If it already exists we have an error since this isnt upsert
        return false;
      }
    }

    //if it doesn't exist then we can add it and unlock before we return
    bucket->list.push_back(std::make_pair(key, val));
    return true;
  }

  /// Insert the provided key/value pair if there is no mapping for the key yet.
  /// If there is a key, then update the mapping by replacing the old value with
  /// the provided value
  ///
  /// @param key    The key to upsert
  /// @param val    The value to upsert
  ///
  /// @return true if the key/value was inserted, false if the key already
  ///         existed in the table and was thus updated instead
  virtual bool upsert(K key, V val) {
    //Get the hash of they key and the corresponding bucket
    size_t hashVal = std::hash<K>()(key);
    size_t index = hashVal % numBuckets;

    // Lock the bucket, then we need to look through it and see if we have that key
    Bucket* bucket = map.at(index);

    //We use lock_guard so when it goes out of scope its released
    std::lock_guard<std::mutex> lock(bucket->mutex);

    //We have to use a pointer to the pair  since we want changes to stay
    for (auto &pair : bucket->list) {
      if (pair.first == key) {
        //If it already exists we still update it but return false
        pair.second = val;
        return false;
      }
    }

    //if it doesn't exist then we can add it and unlock before we return
    bucket->list.push_back(std::make_pair(key, val));
    return true;
  }

  /// Apply a function to the value associated with a given key.  The function
  /// is allowed to modify the value.
  ///
  /// @param key The key whose value will be modified
  /// @param f   The function to apply to the key's value
  ///
  /// @return true if the key existed and the function was applied, false
  ///         otherwise
  virtual bool do_with(K key, std::function<void(V &)> f) {
    //Get the hash of they key and the corresponding bucket
    size_t hashVal = std::hash<K>()(key);
    size_t index = hashVal % numBuckets;

    // Lock the bucket, then we need to look through it and see if we have that key
    Bucket* bucket = map.at(index);

    //We use lock_guard so when it goes out of scope its released
    std::lock_guard<std::mutex> lock(bucket->mutex);

    //We have to use a pointer to the pair  since we want changes to stay
    for (auto &pair : bucket->list) {
      if (pair.first == key) {
        f(pair.second);
        return true;
      }
    }
    return false;
  }

  /// Apply a function to the value associated with a given key.  The function
  /// is not allowed to modify the value.
  ///
  /// @param key The key whose value will be modified
  /// @param f   The function to apply to the key's value
  ///
  /// @return true if the key existed and the function was applied, false
  ///         otherwise
  virtual bool do_with_readonly(K key, std::function<void(const V &)> f) {
    //Get the hash of they key and the corresponding bucket
    size_t hashVal = std::hash<K>()(key);
    size_t index = hashVal % numBuckets;

    // Lock the bucket, then we need to look through it and see if we have that key
    Bucket* bucket = map.at(index);

    //We use lock_guard so when it goes out of scope its released
    std::lock_guard<std::mutex> lock(bucket->mutex);

    //Since its read only we copy the pair and work on that, by value rather than reference
    //access as a const and reference for improvement in speed and prevent modification
    for (const auto& pair : bucket->list) {
      if (pair.first == key) {
        f(pair.second);
        return true;
      }
    }
    return false;
  }

  /// Remove the mapping from a key to its value
  ///
  /// @param key        The key whose mapping should be removed
  ///
  /// @return true if the key was found and the value unmapped, false otherwise
  virtual bool remove(K key) {
    //Get the hash of they key and the corresponding bucket
    size_t hashVal = std::hash<K>()(key);
    size_t index = hashVal % numBuckets;

    // Lock the bucket, then we need to look through it and see if we have that key
    Bucket* bucket = map.at(index);

    //We use lock_guard so when it goes out of scope its released
    std::lock_guard<std::mutex> lock(bucket->mutex);

    //We have to use a pointer to the pair  since we want changes to stay
    //We need manual incrementation and then we can just erase that + starting addr
    for (auto iter = bucket->list.begin(); iter != bucket->list.end(); iter++) {
      if (iter->first == key) {
        bucket->list.erase(iter);
        return true;
      }
    }

    return false;
  }

  /// Apply a function to every key/value pair in the map.  Note that the
  /// function is not allowed to modify keys or values.
  ///
  /// @param f    The function to apply to each key/value pair
  /// @param then A function to run when this is done, but before unlocking...
  ///             useful for 2pl
  virtual void do_all_readonly(std::function<void(const K, const V &)> f,
                               std::function<void()> then) {
    for (auto bucket : map) {
      //to follow 2pl we need to lock every bucket first
      bucket->mutex.lock();
    }

    //Then we can apply the functions using value so its readonly
    for (auto bucket : map) {
      for (auto pair : bucket->list) {
        f(pair.first, pair.second);
      }
    }

    then();

    //We need to manually unlock in reverse
    for (size_t i = map.size(); i > 0; --i) {
      //to follow 2pl we need to unlock every bucket after
      map.at(i - 1)->mutex.unlock();
    }
  }
};


