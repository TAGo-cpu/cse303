#include <cassert>
#include <cstdio>
#include <cstring>
#include <functional>
#include <iostream>
#include <memory>
#include <openssl/rand.h>
#include <openssl/sha.h>
#include <string>
#include <unistd.h>
#include <utility>
#include <vector>

#include "../common/constants.h"
#include "../common/contextmanager.h"
#include "../common/err.h"

#include "authtableentry.h"
#include "gatekeeper.h"
#include "map.h"
#include "map_factories.h"
#include "mru.h"
#include "quotas.h"
#include "storage.h"

using namespace std;

// Forward-declare the function for building a storage factory, so that we can
// create a storage object from this file, without having the implementation on
// hand.
Storage *storage_factory(const std::string &fname, size_t buckets);

/// MyGatekeeper is the student implementation of the Gatekeeper class
class MyGatekeeper : public Gatekeeper {
  /// The upload quota
  const size_t up_quota;

  /// The download quota
  const size_t down_quota;

  /// The requests quota
  const size_t req_quota;

  /// The number of seconds over which quotas are enforced
  const double quota_dur;

  /// The table for tracking the most recently used keys
  mru_manager *mru;

  /// A table for tracking quotas
  Map<string, Quotas *> *quota_table;

  /// The actual storage object
  Storage *my_storage;

  Quotas* getQuota(const string &user) {
    Quotas* quota = nullptr;

    //First we can try to find the users quota if we cant we will create a new one
    quota_table->do_with_readonly(user, [&](Quotas* const &val) {
      quota = val;
    });

    //Return quota immediately
    if (quota != nullptr) {
      return quota;
    }
      //No Quota found, create it and add to table
      quota = new Quotas{
        quota_factory(up_quota, quota_dur),
        quota_factory(down_quota, quota_dur),
        quota_factory(req_quota, quota_dur)
      };

    //Check for race condition with other threads
    bool race_check = false;
    quota_table->insert(user, quota, [&]() {
      race_check = true;
    });

    //There was no race condition so return quota normally
    if (race_check) {
      return quota;
    }

    // Remove additional quota when there is a race condition
    delete quota;
    //Set quota back to a null ptr in case of weird runtime behavior
    quota = nullptr;
    quota_table->do_with_readonly(user, [&](Quotas* const &val) {
      quota = val;
    });

    return quota;
  }

  //I am choosing to make some simple helpers to check quotas since it will be reused and a bit cleaner
  bool checkRequestsQ(const string &user) {
    Quotas* quota = getQuota(user);
    return quota->requests->check_add(1);
  }

  bool checkUploadQ(const string &user, size_t size) {
    Quotas* quota = getQuota(user);
    return quota->uploads->check_add(size);
  }

  bool checkDownloadQ(const string &user, size_t size) {
    Quotas* quota = getQuota(user);
    return quota->downloads->check_add(size);
  }


public:
  /// Construct an empty object and specify the file from which it should be
  /// loaded.  To avoid exceptions and errors in the constructor, the act of
  /// loading data is separate from construction.
  ///
  /// @param fname   The name of the file to use for persistence
  /// @param buckets The number of buckets in the hash table
  /// @param upq     The upload quota
  /// @param dnq     The download quota
  /// @param rqq     The request quota
  /// @param qd      The quota duration
  /// @param top     The size of the "top keys" cache
  MyGatekeeper(const std::string &fname, size_t buckets, size_t upq, size_t dnq,
               size_t rqq, double qd, size_t top)
      : up_quota(upq), down_quota(dnq), req_quota(rqq), quota_dur(qd),
        mru(mru_factory(top)), quota_table(quotatable_factory(buckets)),
        my_storage(storage_factory(fname, buckets)) {}

  /// Destructor for the gatekeeper object.
  virtual ~MyGatekeeper() {
    //Since Quota Table stores pointers we need to go through and delete them first
    quota_table->do_all_readonly(
      [](const string k, Quotas * const &v) {
        delete v;

      },[](){});

    delete mru;
    delete quota_table;
    delete my_storage;
  }

  /// Create a new entry in the Auth table.  If the user already exists, return
  /// an error.  Otherwise, create a salt, hash the password, and then save an
  /// entry with the username, salt, hashed password, and a zero-byte content.
  ///
  /// @param user The user name to register
  /// @param pass The password to associate with that user name
  ///
  /// @return A result tuple, as described in storage.h
  virtual result_t add_user(const string &user, const string &pass) {
    return my_storage->add_user(user, pass);
  }

  /// Set the data bytes for a user, but do so if and only if the password
  /// matches
  ///
  /// @param user    The name of the user whose content is being set
  /// @param pass    The password for the user, used to authenticate
  /// @param content The data to set for this user
  ///
  /// @return A result tuple, as described in storage.h
  virtual result_t set_user_data(const string &user, const string &pass,
                                 const vector<uint8_t> &content) {
    return my_storage->set_user_data(user, pass, content);
  }

  /// Return a copy of the user data for a user, but do so only if the password
  /// matches
  ///
  /// @param user The name of the user who made the request
  /// @param pass The password for the user, used to authenticate
  /// @param who  The name of the user whose content is being fetched
  ///
  /// @return A result tuple, as described in storage.h.  Note that "no data" is
  ///         an error
  virtual result_t get_user_data(const string &user, const string &pass,
                                 const string &who) {
    return my_storage->get_user_data(user, pass, who);
  }

  /// Return a newline-delimited string containing all of the usernames in the
  /// auth table
  ///
  /// @param user The name of the user who made the request
  /// @param pass The password for the user, used to authenticate
  ///
  /// @return A result tuple, as described in storage.h
  virtual result_t get_all_users(const string &user, const string &pass) {
    return my_storage->get_all_users(user, pass);
  }

  /// Authenticate a user
  ///
  /// @param user The name of the user who made the request
  /// @param pass The password for the user, used to authenticate
  ///
  /// @return A result tuple, as described in storage.h
  virtual result_t auth(const string &user, const string &pass) {
    return my_storage->auth(user, pass);
  }

  /// Create a new key/value mapping in the table
  ///
  /// @param user The name of the user who made the request
  /// @param pass The password for the user, used to authenticate
  /// @param key  The key whose mapping is being created
  /// @param val  The value to copy into the map
  ///
  /// @return A result tuple, as described in storage.h
  virtual result_t kv_insert(const string &user, const string &pass,
                             const string &key, const vector<uint8_t> &val) {

    //First we need to check the quotas, for request and upload then we can offload to storage
    if (!checkRequestsQ(user))
      return {false, RES_ERR_QUOTA_REQ, {}};
    if (!checkUploadQ(user, val.size()))
      return {false, RES_ERR_QUOTA_UP, {}};

    //if they have the quota to request and upload we are good and can pass to storage, after storage we also need to add
    // to the MRU with the on_sucess lambda
    return my_storage->kv_insert(user, pass, key, val, [&]() {
      mru->insert(key);
    });
  };

  /// Get a copy of the value to which a key is mapped
  ///
  /// @param user The name of the user who made the request
  /// @param pass The password for the user, used to authenticate
  /// @param key  The key whose value is being fetched
  ///
  /// @return A result tuple, as described in storage.h
  virtual result_t kv_get(const string &user, const string &pass,
                          const string &key) {
    //Get we only need to check request before running
    if (!checkRequestsQ(user))
      return {false, RES_ERR_QUOTA_REQ, {}};

    bool hasDownQ = false;
    result_t res = my_storage->kv_get(user, pass, key, [&](size_t s) {
      //After storage we know how much the download request is so we check now
      if (checkDownloadQ(user, s)) {
        hasDownQ = true;
        mru->insert(key);
      }
    });

    // Return error message if the function call was not successful
    if (!res.succeeded) {
        return res;
    }

    // Return quota error when there is no download quota
    if (!hasDownQ) {
      return {false, RES_ERR_QUOTA_DOWN, {}};
    }

    // Successful method call
    return res;

  };

  /// Delete a key/value mapping
  ///
  /// @param user The name of the user who made the request
  /// @param pass The password for the user, used to authenticate
  /// @param key  The key whose value is being deleted
  ///
  /// @return A result tuple, as described in storage.h
  virtual result_t kv_delete(const string &user, const string &pass,
                             const string &key) {
    // delete is simple and we just need to check request
    if (!checkRequestsQ(user))
      return {false, RES_ERR_QUOTA_REQ, {}};

    return my_storage->kv_delete(user, pass, key, [&]() {
      mru->remove(key);
    });
  };

  /// Insert or update, so that the given key is mapped to the give value
  ///
  /// @param user The name of the user who made the request
  /// @param pass The password for the user, used to authenticate
  /// @param key  The key whose mapping is being upserted
  /// @param val  The value to copy into the map
  ///
  /// @return A result tuple, as described in storage.h.  Note that there are
  ///         two "OK" messages, depending on whether we get an insert or an
  ///         update.
  virtual result_t kv_upsert(const string &user, const string &pass,
                             const string &key, const vector<uint8_t> &val) {
    //For upsert we have request and upload
    if (!checkRequestsQ(user))
      return {false, RES_ERR_QUOTA_REQ, {}};
    if (!checkUploadQ(user, val.size()))
      return {false, RES_ERR_QUOTA_UP, {}};

    return my_storage->kv_upsert(user, pass, key, val, [&]() {
      mru->insert(key);
    });
  };

  /// Return all of the keys in the kv_store, as a "\n"-delimited string
  ///
  /// @param user The name of the user who made the request
  /// @param pass The password for the user, used to authenticate
  ///
  /// @return A result tuple, as described in storage.h
  virtual result_t kv_all(const string &user, const string &pass) {
    //need to check req quota then download after we know size
    if (!checkRequestsQ(user))
      return {false, RES_ERR_QUOTA_REQ, {}};

    result_t res = my_storage->kv_all(user, pass, []() {});

    if (res.succeeded) {
      if (!checkDownloadQ(user, res.data.size()))
        return {false, RES_ERR_QUOTA_DOWN, {}};
    }

    return res;
  };

  /// Return all of the keys in the kv_store's MRU cache, as a "\n"-delimited
  /// string
  ///
  /// @param user The name of the user who made the request
  /// @param pass The password for the user, used to authenticate
  ///
  /// @return A result tuple, as described in storage.h
  virtual result_t kv_top(const string &user, const string &pass) {
    //This is just a request of the MRU cache so we will just check requestQ
    if (!checkRequestsQ(user))
      return {false, RES_ERR_QUOTA_REQ, {}};

    result_t authRes = my_storage->auth(user, pass);
    if (authRes.succeeded) {
      string top = mru->get();

      // Error checking when K/V store is empty
      if (top.empty()) {
        return {false, RES_ERR_NO_DATA, {}};
      }

      //If we suceed we can check downloadQ since we know size now
      if (checkDownloadQ(user, top.size())) {
        return {true, RES_OK, vector<uint8_t>(top.begin(), top.end())};
      }
      return {false, RES_ERR_QUOTA_DOWN, {}};
    }

    return {false, RES_ERR_LOGIN, {}};
  };

  /// Shut down the gatekeeper when the server stops.  This method needs to
  /// close any open files related to incremental persistence.  It also needs to
  /// clean up any state related to .so files.  This is only called when all
  /// threads have stopped accessing the Gatekeeper object.
  virtual void shutdown() { my_storage->shutdown(); }

  /// Write the entire Gatekeeper object to the file specified by this.filename.
  /// To ensure durability, Gatekeeper must be persisted in two steps.  First,
  /// it must be written to a temporary file (this.filename.tmp).  Then the
  /// temporary file can be renamed to replace the older version of the
  /// Gatekeeper object.
  ///
  /// @return A result tuple, as described in storage.h
  virtual result_t save_file() { return my_storage->save_file(); }

  /// Populate the Gatekeeper object by loading this.filename.  Note that load()
  /// begins by clearing the maps, so that when the call is complete, exactly
  /// and only the contents of the file are in the Gatekeeper object.
  ///
  /// @return A result tuple, as described in storage.h.  Note that a
  ///         non-existent file is not an error.
  virtual result_t load_file() { return my_storage->load_file(); }
};

/// Create an empty Gatekeeper object and specify the file from which it should
/// be loaded.  To avoid exceptions and errors in the constructor, the act of
/// loading data is separate from construction.
///
/// @param fname   The name of the file to use for persistence
/// @param buckets The number of buckets in the hash table
/// @param upq     The upload quota
/// @param dnq     The download quota
/// @param rqq     The request quota
/// @param qd      The quota duration
/// @param top     The size of the "top keys" cache
Gatekeeper *gatekeeper_factory(const std::string &fname, size_t buckets,
                               size_t upq, size_t dnq, size_t rqq, double qd,
                               size_t top) {
  return new MyGatekeeper(fname, buckets, upq, dnq, rqq, qd, top);
}