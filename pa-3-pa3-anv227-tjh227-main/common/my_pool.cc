#include <atomic>
#include <condition_variable>
#include <functional>
#include <iostream>
#include <queue>
#include <thread>
#include <unistd.h>

#include "pool.h"

using namespace std;

class my_pool : public thread_pool {

  // Hint: the reference solution uses an atomic variable, a queue, a mutex, a
  // condition variable, two function pointers, and a vector.  You probably
  // can't implement a pool with less.

  //bool used to check if a thread is running or not
  atomic<bool> received_shutdown;

  //queue used for the socket descriptors for the threads
  queue<int> task_queue;

  //used as the lock throughout the file that is used with shared data
  mutex queue_lock;

  //condition variable used for wait
  condition_variable queue_cv;

  //vector with all the threads
  vector<thread> pool;

  //the handler that runs to use the socket descriptor
  function<bool(int)> service_routine;

  //shutdown handler for when the pool is shut down
  function<void()> shutdown_handler;

  // Hint: you might want to add additional private methods to this class.  For
  // example, in the reference solution, one of the methods of this class is the
  // function that each thread runs.

  //helper method for each thread in the pool
  //used to go check through any work, do it, and continue until there is a shutdown
private: void thread_task() {
    //continuously do work and check for work until the pool is deactivated
    while (received_shutdown == false) {
      //set a default socket descriptor to invalid so nothing is accidentally processed
      int sd = -1;

      //initialize a lock when accessing shared data
      //unique lock is used because condition variables are used as well as unlocking
      unique_lock<mutex> lock(queue_lock);
      //continuous check to see if there is any work and if the pool is still active
      //if so, the thread can now sleep and there is no busy waiting
      while (task_queue.empty() && !received_shutdown.load()) {
        queue_cv.wait(lock);
      }

      // the pool is shut down when there is no more active and if there is nothing in the queue
      if (received_shutdown.load() && task_queue.empty()) {
        return;
      }

      //shared data, checks if the queue is empty and if not the socket descriptor is taken and popped from queue,
      //this is a FIFO structure
      if (!task_queue.empty()) {
        sd = task_queue.front();
        task_queue.pop();
      }

      //since sd is updated, shared data access is done for this loop and now the lock is released
      lock.unlock();

      // processes the sd connection from the queue
      if (sd != -1) {
        bool request = service_routine(sd);
        //close connection of sd after being processed by handler
        close(sd);

        // if handler returned true, then the pool is terminated

        if (request) {
          {
            //acquire lock to prevent race conditions
            unique_lock<mutex> shutdown_lock(queue_lock);
            received_shutdown = true;
            queue_cv.notify_all();
          }

          //check to make sure handler is not null
          if (shutdown_handler) {
            shutdown_handler();
          }

          return;
        }
      }
    }
  }

public:
  /// construct a thread pool by providing a size and the function to run on
  /// each element that arrives in the queue
  ///
  /// @param size    The number of threads in the pool
  /// @param handler The code to run whenever something arrives in the pool
  my_pool(int size, function<bool(int)> handler) {

    //set variables for the helper function to run
    received_shutdown = false;
    service_routine = handler;
    shutdown_handler = nullptr;

    // each thread is added into the pool as well as the call for the function to run each thread
    for (int i = 0; i < size; ++i) {
      pool.emplace_back(&my_pool::thread_task, this);
    }

  }


  /// destruct a thread pool
  ///
  /// Hint: If you do things right, you probably won't need to write a
  /// destructor
  virtual ~my_pool() = default;

  /// Allow a user of the pool to provide some code to run when the pool decides
  /// it needs to shut down.
  ///
  /// @param func The code that should be run when the pool shuts down
  virtual void set_shutdown_handler(function<void()> func) {
    // Hint: You probably just need to save the function for later.

    //sets the shutdown handler pointer to func
    shutdown_handler = func;
  }

  /// Allow a user of the pool to see if the pool has been shut down
  virtual bool check_active() {
    return !received_shutdown.load();
  }

  /// Shutting down the pool can take some time.  await_shutdown() lets a user
  /// of the pool wait until the threads are all done servicing clients.
  virtual void await_shutdown() {

      //goes through all threads and blocks the program from continuing until all threads have finished
      for (auto &thread : pool) {
        if (thread.joinable()) {
          thread.join();
        }
      }
  }

  /// When a new connection arrives at the server, it calls this to pass the
  /// connection to the pool for processing.
  ///
  /// @param sd The socket descriptor for the new connection
  virtual void service_connection(int sd) {
    {

      //lock guard is used because all that needs to be done is push the sd into the queue and nothing else
      //lock guard is unlocked when functional call ends as it goes out of scope
      lock_guard<mutex> lock(queue_lock);
      task_queue.push(sd);
    }
    //notify a thread to now run the sd
    queue_cv.notify_one();
  }
};

/// Create a thread_pool object.
///
/// We use a factory pattern (with private constructor) to ensure that anyone
thread_pool *pool_factory(int size, function<bool(int)> handler) {
  // Hint: Don't change this function!
  return new my_pool(size, handler);
}