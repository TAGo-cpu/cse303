#include <atomic>
#include <dlfcn.h>
#include <iostream>
#include <memory>
#include <mutex>
#include <shared_mutex>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

#include "../common/constants.h"
#include "../common/contextmanager.h"
#include "../common/err.h"
#include "../common/file.h"

#include "functable.h"
#include "functypes.h"

using namespace std;

/// func_table is a table that stores functions that have been registered with
/// our server, so that they can be invoked by clients on the key/value pairs in
/// kv_store.
class my_functable : public FuncTable {

  struct registration {
    void *handle;        // .so handle
    map_func mapper;     // ptr to map function
    reduce_func reducer; // ptr to reduce function
  };

  // Table for storing new functions
  unordered_map<string, registration> loaded_funcs;

  // Utilized to make unique filename
  atomic<int> uid_generator;

  // Lock implemented for function calls
  shared_mutex lock;

public:
  /// Construct a function table for storing registered functions
  my_functable() {
    // No need to initialize values
  }

  /// Destruct a function table
  virtual ~my_functable() {
    //Shutdown running so files and clear table
    shutdown();
  }

  /// Register the map() and reduce() functions from the provided .so, and
  /// associate them with the provided name.
  ///
  /// @param mrname The name to associate with the functions
  /// @param so     The so contents from which to find the functions
  ///
  /// @return a status message
  virtual std::string register_mr(const std::string &mrname,
                                  const std::vector<uint8_t> &so) {

    // Creating a unique filename for this function
    string unique_filename = SO_PREFIX + to_string(uid_generator++) + ".so";

    // Save the unique filename into a temporary file, return error otherwise if write fails
    if (!write_file(unique_filename, so, 0)) {
      return RES_ERR_SERVER;
    }

    // Using dlopen to open temp file and save as the handle
    // dlopen manpage utilized to understand the use of flags
    // RTLD_NOW mode used to resolve all symbols immediately when called in case of errors in file formatting
    // RTLD_LOCAL makes code not available to other objects, making it safer for the entire system
    void* handle = dlopen(unique_filename.c_str(), RTLD_NOW | RTLD_LOCAL);

    if (!handle) {
      // If dlopen fails the temp file is now corrupt, so it is removed and an error is sent
      remove(unique_filename.c_str());
      return RES_ERR_SO;
    }


    // Check if there are errors if so, close the handler and remove incorrect files and return an error
    if (dlsym(handle, MAP_FUNC_NAME.c_str()) == nullptr) {
      dlclose(handle);
      remove(unique_filename.c_str());
      return RES_ERR_SO;
    }

    // Get the map function using dlsym
    void* map_symbol = dlsym(handle, MAP_FUNC_NAME.c_str());

    // Repeat process for reduce function
    // Check if there are errors if so, close the handler and remove incorrect files and return an error
    if (dlsym(handle, REDUCE_FUNC_NAME.c_str()) == nullptr) {
      dlclose(handle);
      remove(unique_filename.c_str());
      return RES_ERR_SO;
    }

    void* reduce_symbol = dlsym(handle, REDUCE_FUNC_NAME.c_str());

    // Acquire lock in exclusive mode to insert new entry in table
    unique_lock<shared_mutex> exclusive_lock(lock);

    // Check if function already exists
    if (loaded_funcs.find(mrname) != loaded_funcs.end()) {
      // Return error when a function is re-registered
      dlclose(handle);
      remove(unique_filename.c_str());
      return RES_ERR_FUNC;
    }

    // Utilize registration struct to insert new entry into table
    registration new_entry;
    new_entry.handle = handle;
    new_entry.mapper = (map_func)map_symbol;
    new_entry.reducer = (reduce_func)reduce_symbol;
    loaded_funcs[mrname] = new_entry;

    // Return okay when the method call was successful
    return RES_OK;
  }


  /// Get the (already-registered) map() and reduce() functions associated with
  /// a name.
  ///
  /// @param name The name with which the functions were mapped
  ///
  /// @return A pair of function pointers, or {nullptr, nullptr} on error
  virtual std::pair<map_func, reduce_func> get_mr(const std::string &mrname) {

    // Acquire lock in shared mode
    shared_lock<shared_mutex> shared_lock(lock);

    // Return nullptr when no such value exists in table
    if (loaded_funcs.find(mrname) == loaded_funcs.end()) {
      return {nullptr, nullptr};
    }

    // Get value corresponding to mrname from table
    unordered_map<string, registration>::iterator mrname_val = loaded_funcs.find(mrname);

    // Return pair of function pointers when the name is found in the table
    return {mrname_val->second.mapper, mrname_val->second.reducer};
  }

  /// When the function table shuts down, we need to de-register all the .so
  /// files that were loaded.
  virtual void shutdown() {

    // Acquire lock in exclusive mode
    unique_lock<shared_mutex> exclusive_lock(lock);

    // Close all so files from the registration
    for (const auto &file : loaded_funcs) {
      dlclose(file.second.handle);
    }

    // Clear out the result of the values from the table
    loaded_funcs.clear();
  }
};

/// Create a FuncTable
FuncTable *functable_factory() { return new my_functable(); };