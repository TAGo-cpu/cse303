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
#include "map.h"
#include "map_factories.h"
#include "persist.h"
#include "storage.h"

using namespace std;

//Not mentioned but I think we need it since there is no other hash function
/// Append a salt to a password, hash it, and return the result
///
/// @param pass The plain-text password to hash
/// @param salt The salt to use with the password
///
/// @return The hashed and salted password
vector<uint8_t> hash_pass(string pass, vector<uint8_t> salt) {
  vector<uint8_t> saltedPass(pass.begin(), pass.end());
  saltedPass.insert(saltedPass.end(), salt.begin(), salt.end());

  vector<uint8_t> passHash(EVP_MD_size(EVP_sha256()));
  EVP_MD_CTX *mdctx = EVP_MD_CTX_new();
  EVP_DigestInit_ex(mdctx, EVP_sha256(), NULL);
  EVP_DigestUpdate(mdctx, saltedPass.data(), saltedPass.size());
  unsigned int size;
  EVP_DigestFinal_ex(mdctx, passHash.data(), &size);
  EVP_MD_CTX_free(mdctx);
  return passHash;
}

/// MyStorage is the student implementation of the Storage class
class MyStorage : public Storage {
  /// The map of authentication information, indexed by username
  Map<string, AuthTableEntry> *auth_table;

  /// The map of key/value pairs
  Map<string, vector<uint8_t>> *kv_store;

  /// The name of the file from which the Storage object was loaded, and to
  /// which we persist the Storage object every time it changes
  const string filename;

  /// The open file
  FILE *storage_file = nullptr;

public:
  /// Construct an empty object and specify the file from which it should be
  /// loaded.  To avoid exceptions and errors in the constructor, the act of
  /// loading data is separate from construction.
  ///
  /// @param fname   The name of the file to use for persistence
  /// @param buckets The number of buckets in the hash table
  MyStorage(const std::string &fname, size_t buckets)
    : auth_table(authtable_factory(buckets)),
      kv_store(kvstore_factory(buckets)), filename(fname) {
  }

  /// Destructor for the storage object.
  virtual ~MyStorage() {
    if (storage_file != nullptr) {
      fclose(storage_file);
    }
    delete auth_table;
    delete kv_store;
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
    //We should directly check if the user exists using auth is bad since if a wrong password is provided it can overwrite
    bool found = false;
    auth_table->do_with_readonly(user, [&found](const AuthTableEntry &E) {
      //If they are not there this would never run so we can simply set it here
      found = true;
    });

    if (found)
      return {false, "ERR_USER_EXISTS"};

    //If not we can add the user, now we need to create a salt for the users password
    //Salt is 16 bytes
    vector<uint8_t> salt(16);
    if (!RAND_bytes(salt.data(), 16)) {
      return {false, RES_ERR_SERVER};
    }

    //Once we have this salt, then we need to hash the users password+salt then add the hash and salt to the entry
    vector<uint8_t> passHash = hash_pass(pass, salt);
    AuthTableEntry userInfo = {user, salt, passHash, {}};
    auth_table->insert(user, userInfo, [&] {
      // For new user registration, we write a full AUTH entry
      vector<uint8_t> userData;

      uint32_t userLength = userInfo.username.length();
      uint32_t saltLength = userInfo.salt.size();
      uint32_t hashLength = userInfo.pass_hash.size();
      uint32_t contentLength = userInfo.content.size();

      vector lenList = {userLength, saltLength, hashLength, contentLength};

      //We need to loop through each and store each byte in little endian order
      for (u_int32_t L: lenList) {
        //We bit shift and add the corresponding byte to keep little endian
        userData.push_back(L & 0xFF);
        userData.push_back((L >> 8) & 0xFF);
        userData.push_back((L >> 16) & 0xFF);
        userData.push_back((L >> 24) & 0xFF);
      }

      //Then we can add the items themselves
      userData.insert(userData.end(), userInfo.username.begin(), userInfo.username.end());
      userData.insert(userData.end(), userInfo.salt.begin(), userInfo.salt.end());
      userData.insert(userData.end(), userInfo.pass_hash.begin(), userInfo.pass_hash.end());
      userData.insert(userData.end(), userInfo.content.begin(), userInfo.content.end());

      //finally we can see if we need any padding, as we need increments of 4 bytes
      while (userData.size() % 4 != 0) {
        userData.insert(userData.end(), 0);
      }

      // Write full AUTH entry to file
      string header = "AUTH";
      vector<uint8_t> fullEntry;
      fullEntry.insert(fullEntry.end(), header.begin(), header.end());
      fullEntry.insert(fullEntry.end(), userData.begin(), userData.end());
      fwrite(fullEntry.data(), fullEntry.size(), 1, storage_file);
      fflush(storage_file);
      fsync(fileno(storage_file));
    });
    return {true, RES_OK};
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
    // NB: These asserts are to prevent compiler warnings
    assert(user.length() > 0);
    assert(pass.length() > 0);
    assert(content.size() > 0);

    if (!auth(user, pass).succeeded) {
      //Invalid Credentials
      return {false, RES_ERR_LOGIN};
    }

    //If not we have an authenticated user, we should get their data, change the content and upsert
    AuthTableEntry userInfo;
    auth_table->do_with_readonly(user, [&userInfo](const AuthTableEntry &E) {
      userInfo = E;
    });

    userInfo.content = content;
    //Here ins can never run since an existing user must initate it so we only need to worry about update,
    //Update uses AUP_ (AUTHDIFF) format for profile updates
    auth_table->upsert(user, userInfo, [] {}, [&] {
      // Use AUP_ format for profile updates (not KVU_)
      // log_sv will handle the formatting: delimiter + username_len + content_len + username + content + padding
      log_sv(storage_file, "AUP_", user, content);
    });

    return {true, RES_OK};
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
    // NB: These asserts are to prevent compiler warnings
    assert(user.length() > 0);
    assert(pass.length() > 0);
    assert(who.length() > 0);

    if (!auth(user, pass).succeeded) {
      //Invalid Credentials
      return {false, RES_ERR_LOGIN};
    }

    //We have an authenticated user we can provide the data
    //Need a lambda to take information from the matching user

    AuthTableEntry userInfo;
    bool foundUser = false;

    auth_table->do_with_readonly(who, [&userInfo, &foundUser](const AuthTableEntry &E) {
      userInfo = E;
      foundUser = true;
    });

    if (foundUser) {
      if (userInfo.content.empty()) {
        return {false, RES_ERR_NO_DATA};
      }
      //If we have valid data we can return it here
      return {true, RES_OK, userInfo.content};
    }
    return {false, RES_ERR_NO_USER};
  }

  /// Return a newline-delimited string containing all of the usernames in the
  /// auth table
  ///
  /// @param user The name of the user who made the request
  /// @param pass The password for the user, used to authenticate
  ///
  /// @return A result tuple, as described in storage.h
  virtual result_t get_all_users(const string &user, const string &pass) {
    // NB: These asserts are to prevent compiler warnings
    assert(user.length() > 0);
    assert(pass.length() > 0);

    if (!auth(user, pass).succeeded) {
      //Failed to auth user
      return {false, RES_ERR_LOGIN};
    }

    string userList;
    //User a lambda to iterate through the list of users and add the username to userList newline seperated
    //We can ignore the key here
    auth_table->do_all_readonly([&userList](const auto &, const AuthTableEntry &E) {
      if (!userList.empty()) {
        //We only want a NL if the list is not empty giving us no trailing or leading NL
        userList += "\n";
      }
      userList += E.username;
    },
    []() {
      // nothing to do after iteration
    }
    );

    //we then need to turn the string list into a vector to return it, we contruct the vector using the raw data begining at userList begin ending at end
    return {true, RES_OK, vector<uint8_t>(userList.begin(), userList.end())};
  }

  /// Authenticate a user
  ///
  /// @param user The name of the user who made the request
  /// @param pass The password for the user, used to authenticate
  ///
  /// @return A result tuple, as described in storage.h
  virtual result_t auth(const string &user, const string &pass) {
    bool authSuccess = false;

    //Pass a lambda function that will check if the password for the found user in the map function matches the password supplied
    auth_table->do_with_readonly(user, [&authSuccess, pass](const AuthTableEntry &E) {
      //Get the users Hash
      vector<uint8_t> passHash = hash_pass(pass, E.salt);
      if (passHash == E.pass_hash) {
        authSuccess = true;
      }
    });

    if (authSuccess) {
      return {true, RES_OK};
    }
    return {false, RES_ERR_LOGIN};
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
    //Deal with user authentication
    if (!auth(user, pass).succeeded) {
      //Failed to auth user
      return {false, RES_ERR_LOGIN};
    }

    if (kv_store->insert(key, vector(val), [&] {
      if (storage_file == nullptr) {
        return;
      }
      //Need to add the insert transaction KVKV in this case
      // log_sv will handle the formatting: delimiter + key_len + val_len + key + val + padding
      log_sv(storage_file, "KVKV", key, val);
    }))
      return {true, RES_OK, {}};
    return {false, RES_ERR_KEY, {}};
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
    //Deal with user authentication
    if (!auth(user, pass).succeeded) {
      //Failed to auth user
      return {false, RES_ERR_LOGIN};
    }

    //obtain the value  when the key exists
    vector<uint8_t> value;
    bool valid_key = kv_store->do_with_readonly(key, [&value](const auto &E) {
      value = E;
    });

    //if method returns false, then error should run because key is invalid
    if (!valid_key) {
      return {false, RES_ERR_KEY};
    }
    return {true, RES_OK, value};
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
    //Deal with user authentication
    if (!auth(user, pass).succeeded) {
      //Failed to auth user
      return {false, RES_ERR_LOGIN};
    }

    if (kv_store->remove(key, [&] {
      log_s(storage_file, "KVD_", key);
    }))
      return {true, RES_OK, {}};
    return {false, RES_ERR_KEY, {}};
  };

  /// Insert or update, so that the given key is mapped to the give value
  ///
  /// @param user The name of the user who made the request
  /// @param pass The password for the user, used to authenticate
  /// @param key  The key whose mapping is being upserted
  /// @param val  The value to copy into the map
  ///
  /// @return A result tuple, as described in storage.h.  Note that there are
  /// two
  ///         "OK" messages, depending on whether we get an insert or an update.
  virtual result_t kv_upsert(const string &user, const string &pass,
                             const string &key, const vector<uint8_t> &val) {
    //Deal with user authentication
    if (!auth(user, pass).succeeded) {
      //Failed to auth user
      return {false, RES_ERR_LOGIN};
    }

    //Here we need a lambda to deal with upsert
    if (kv_store->upsert(key, vector(val), [&] {
      //Need to add the insert transaction KVKV in this case
      // log_sv will handle the formatting: delimiter + key_len + val_len + key + val + padding
      log_sv(storage_file, "KVKV", key, val);
    }, [&] {
      //Deal with update here - use KVU_ format
      // log_sv will handle the formatting: delimiter + key_len + val_len + key + val + padding
      log_sv(storage_file, "KVU_", key, val);
    }))
      return {true, RES_OKINS, {}};
    return {true, RES_OKUPD, {}};
  };

  /// Return all of the keys in the kv_store, as a "\n"-delimited string
  ///
  /// @param user The name of the user who made the request
  /// @param pass The password for the user, used to authenticate
  ///
  /// @return A result tuple, as described in storage.h
  virtual result_t kv_all(const string &user, const string &pass) {
    //Deal with user authentication
    if (!auth(user, pass).succeeded) {
      //Failed to auth user
      return {false, RES_ERR_LOGIN};
    }

    //Key String, \n delimited
    string keys;

    kv_store->do_all_readonly([&keys](const auto &K, const auto &V) {
      //Do this so we dont add a new line at the beginning
      if (!keys.empty()) {
        keys += "\n";
      }
      keys += K;
    },
    []() {
      // nothing to do after iteration
    });

    //if keys is empty, then return error no data
    if (keys.empty()) {
      return {false, RES_ERR_NO_DATA};
    }

    return {true, RES_OK, vector<uint8_t>(keys.begin(), keys.end())};
  };

  /// Shut down the storage when the server stops.  This method needs to close
  /// any open files related to incremental persistence.  It also needs to clean
  /// up any state related to .so files.  This is only called when all threads
  /// have stopped accessing the Storage object.
  virtual void shutdown() {
    if (storage_file != nullptr) {
      fclose(storage_file);
      storage_file = nullptr;
    }
  }

  /// Write the entire Storage object to the file specified by this.filename. To
  /// ensure durability, Storage must be persisted in two steps.  First, it must
  /// be written to a temporary file (this.filename.tmp).  Then the temporary
  /// file can be renamed to replace the older version of the Storage object.
  ///
  /// @return A result tuple, as described in storage.h
  virtual result_t save_file() {
    // Close log before saving the tmp file to ensure persistent data and so nothing is mishandled
    if (storage_file != nullptr) {
      fclose(storage_file);
      storage_file = nullptr;
    }

    FILE *outputFilePtr = fopen((this->filename + ".temp").c_str(), "w");

    if (outputFilePtr == nullptr) {
      // Open file again so the system can continue using it with other functions
      storage_file = fopen(filename.c_str(), "a");
      return {false, "Error creating file" + filename, {}};
    }

    //First we can process the Auth Table with the same lambda logic as before, where do_all_readonly handles each entry
    auth_table->do_all_readonly([&outputFilePtr](const string &key, const AuthTableEntry &E) {
      vector<uint8_t> userData;

      //We can easily append the header
      string header = "AUTH";

      //We use insert to add to the end of the userData and add each but of AUTH
      userData.insert(userData.end(), header.begin(), header.end());

      //Then we need the lengths of all the data
      //We can use just length for user and password since they use 1 byte characters, simmilar for vector since it is all 8 bit
      u_int32_t const userLength = E.username.length();

      //This needs to change to store salt and the hashed password instead of plain text
      u_int32_t const passSaltLength = E.salt.size();
      u_int32_t const passHashLength = E.pass_hash.size();

      u_int32_t const dataLength = E.content.size();
      //LEN should be stored in 32 bit, or 4 bytes for lengths. Also it is not specified but we will store in little endian


      vector lenList = {userLength, passSaltLength, passHashLength, dataLength};

      //We need to loop through each and store each byte in little endian order
      for (u_int32_t L : lenList) {
        //We bit shift and add the corresponding byte to keep little endian
        userData.push_back(L & 0xFF);
        userData.push_back((L >> 8) & 0xFF);
        userData.push_back((L >> 16) & 0xFF);
        userData.push_back((L >> 24) & 0xFF);
      }

      //Then we can add the items themselves
      userData.insert(userData.end(), E.username.begin(), E.username.end());
      userData.insert(userData.end(), E.salt.begin(), E.salt.end());
      userData.insert(userData.end(), E.pass_hash.begin(), E.pass_hash.end());
      userData.insert(userData.end(), E.content.begin(), E.content.end());

      //finally we can see if we need any padding, as we need increments of 4 bytes
      while (userData.size() % 4 != 0) {
        userData.insert(userData.end(), 0);
      }

      //Then finally we can write this user entry to the file
      fwrite(userData.data(), userData.size(), 1, outputFilePtr);
    },
    //We have nothing to do here but it is required syntax
    []{}
    );

    //Now we can handle the KV Store
    kv_store->do_all_readonly([&outputFilePtr](const auto &K, const auto &V) {
      vector<uint8_t> kvData;

      //We can easily append the header
      string header = "KVKV";
      kvData.insert(kvData.end(), header.begin(), header.end());


      //Then we need the lengths of all the data
      //We can use just length for user and password since they use 1 byte characters, simmilar for vector since it is all 8 bit
      u_int32_t const keyLength = K.size();
      u_int32_t const valueLength = V.size();

      vector lenList = {keyLength, valueLength};

      //We need to loop through each and store each byte in little endian order
      for (u_int32_t L : lenList) {
        //We bit shift and add the corresponding byte to keep little endian
        kvData.push_back(L & 0xFF);
        kvData.push_back((L >> 8) & 0xFF);
        kvData.push_back((L >> 16) & 0xFF);
        kvData.push_back((L >> 24) & 0xFF);
      }

      kvData.insert(kvData.end(), K.begin(), K.end());
      kvData.insert(kvData.end(), V.begin(), V.end());

      //finally we can see if we need any padding, as we need increments of 4 bytes
      while (kvData.size() % 4 != 0) {
        kvData.insert(kvData.end(), 0);
      }

      //Then finally we can write this user entry to the file
      fwrite(kvData.data(), kvData.size(), 1, outputFilePtr);
    },[]{}
    );


    //Make sure to close the file
    fclose(outputFilePtr);

    //We also need to now rename the file to remove the.temp
    if (rename((this->filename + ".temp").c_str(), this->filename.c_str())) {
      // When error occurs do the same thing and open the storage file for other functions to use
      storage_file = fopen(filename.c_str(), "a");
      return {false, "File rename Failed"};
    }

    // Once saving is complete, reopen logfile for other functions to use and proceed
    storage_file = fopen(filename.c_str(), "a");

    return {true, RES_OK, {}};
  }

  /// Populate the Storage object by loading this.filename.  Note that load()
  /// begins by clearing the maps, so that when the call is complete, exactly
  /// and only the contents of the file are in the Storage object.
  ///
  /// @return A result tuple, as described in storage.h.  Note that a
  ///         non-existent file is not an error.
  virtual result_t load_file() {
    FILE *load_file = fopen(filename.c_str(), "r");

    //Invalid file error and returns from function
    if (load_file == nullptr) {
      //Ensures that the log file is properly open for future actions by the system
      storage_file = fopen(filename.c_str(), "a");
      return {true, "File not found: " + filename, {}};
    }

    //We can clear both tables in case there is something there
    auth_table->clear();
    kv_store->clear();

    // Loop to go through one entry at a time rather than load the entire file to save on storage
    while (true) {
      // Then we need to consume the header based on what it is either Auth or KVKV
      // Allocate 4 bytes for header
      string header(4, '\0');

      //Verify if the header is valid, if not the function ends because we read eof or an error
      if (fread(&header[0], 1, 4, load_file) != 4) {
        break;
      }

      //Check Header
      if (header != "AUTH" && header != "KVKV" && header != "AUP_" && header != "KVU_" && header != "KVD_") {
        //Safely close file and return header
        fclose(load_file);
        return {false, "Corrupted Data: " + filename, {}};
      }

      if (header == "AUTH") {
        //Next we need to read the lengths each being 4 bytes
        u_int32_t userLength, passSaltLength, passHashLength, dataLength;
        vector lenList = {&userLength, &passSaltLength, &passHashLength, &dataLength};

        for (u_int32_t *L: lenList) {
          //We can set the next 4 bytes into the length values, we or each of the values to make 1


          uint8_t bytes[4];
          //Read in the 4 bytes for length, if there is not enough there is an error
          if (fread(bytes, 1, 4, load_file) != 4) {
            fclose(load_file);
            return {false, "Corrupted Data: " + filename, {}};
          }
          //Using little endian format and binary shift obtain the length value
          *L = bytes[0] | bytes[1] << 8 | bytes[2] << 16 | bytes[3] << 24;
        }

        //Now only user needs to be a string the other 3 are simply vectors of bytes
        vector<char> user_data(userLength);
        //Verify that the proper username length was obtained from the file
        if (fread(user_data.data(), 1, userLength, load_file) != userLength) {
          fclose(load_file);
          return {false, "Corrupted Data: " + filename, {}};
        }

        //Create the string for the actual username
        string userName(user_data.begin(), user_data.end());

        vector<uint8_t> passSalt(passSaltLength);
        vector<uint8_t> passHash(passHashLength);
        vector<uint8_t> content(dataLength);

        //Same logic as username, obtain all data and store into variables
        if (fread(passSalt.data(), 1, passSaltLength, load_file) != passSaltLength) {
          fclose(load_file);
          return {false, "Corrupted Data: " + filename, {}};
        }
        if (fread(passHash.data(), 1, passHashLength, load_file) != passHashLength) {
          fclose(load_file);
          return {false, "Corrupted Data: " + filename, {}};
        }
        if (fread(content.data(), 1, dataLength, load_file) != dataLength) {
          fclose(load_file);
          return {false, "Corrupted Data: " + filename, {}};
        }

        //Calculate the padding to ensure message length is factor of 4
        uint32_t padding = 4 - ((4 + 16 + userLength + passSaltLength + passHashLength + dataLength) % 4);
        //Used to skip over the padding bytes of the file message
        if (padding > 0 && padding < 4) {
          //Use SEEK_CUR to start at current position to skip padding bytes for consistent reading
          fseek(load_file, padding, SEEK_CUR);
        }

        AuthTableEntry tempEntry = {userName, passSalt, passHash, content};
        auth_table->insert(userName, tempEntry, [] {
        });
      } else if (header == "KVKV") {
        //Now we can deal with the Key Value Table
        u_int32_t keyLength, valueLength;
        vector lenList = {&keyLength, &valueLength};

        for (u_int32_t *L: lenList) {
          //We can set the next 4 bytes into the length values, we or each of the values to make 1
          uint8_t bytes[4];
          if (fread(bytes, 1, 4, load_file) != 4) {
            fclose(load_file);
            return {false, "Corrupted Data: " + filename, {}};
          }
          *L = bytes[0] | bytes[1] << 8 | bytes[2] << 16 | bytes[3] << 24;
        }

        //Now obtain the actual data from key and value
        vector<char> key_Data(keyLength);
        if (fread(key_Data.data(), 1, keyLength, load_file) != keyLength) {
          fclose(load_file);
          return {false, "Corrupted Data: " + filename, {}};
        }
        string key(key_Data.begin(), key_Data.end());
        vector<uint8_t> value;
        value.resize(valueLength);
        if (fread(value.data(), 1, valueLength, load_file) != valueLength) {
          fclose(load_file);
          return {false, "Corrupted Data: " + filename, {}};
        }

        //Calculate the padding to ensure message length is factor of 4
        uint32_t padding = 4 - ((4 + 8 + keyLength + valueLength) % 4);
        //Used to skip over the padding bytes of the file message
        if (padding > 0 && padding < 4) {
          //Use SEEK_CUR to start at current position to skip padding bytes for consistent reading
          fseek(load_file, padding, SEEK_CUR);
        }


        //Add our keyvalue pairs to the list
        kv_store->insert(key, value, [] {
        });
      } else if (header == "AUP_") {
        //Handle Auth Profile Update diff
        u_int32_t userLength, contentLength;
        vector lenList = {&userLength, &contentLength};

        for (u_int32_t *L: lenList) {
          //We can set the next 4 bytes into the length values, we or each of the values to make 1
          uint8_t bytes[4];
          if (fread(bytes, 1, 4, load_file) != 4) {
            fclose(load_file);
            return {false, "Corrupted Data: " + filename, {}};
          }
          *L = bytes[0] | bytes[1] << 8 | bytes[2] << 16 | bytes[3] << 24;
        }

        //Get the username
        vector<char> user_data(userLength);
        if (fread(user_data.data(), 1, userLength, load_file) != userLength) {
          fclose(load_file);
          return {false, "Corrupted Data: " + filename, {}};
        }
        string userName(user_data.begin(), user_data.end());

        //Obtain the content from the file
        vector<uint8_t> content;
        content.resize(contentLength);
        if (fread(content.data(), 1, contentLength, load_file) != contentLength) {
          fclose(load_file);
          return {false, "Corrupted Data: " + filename, {}};
        }

        //Calculate the padding to ensure message length is factor of 4
        uint32_t padding = 4 - ((4 + 8 + userLength + contentLength) % 4);
        //Used to skip over the padding bytes of the file message
        if (padding > 0 && padding < 4) {
          //Use SEEK_CUR to start at current position to skip padding bytes for consistent reading
          fseek(load_file, padding, SEEK_CUR);
        }

        //Store content for the user
        auth_table->do_with(userName, [&content](AuthTableEntry &entry) {
          entry.content = content;
        });
      } else if (header == "KVU_") {
        u_int32_t keyLength, valueLength;
        vector lenList = {&keyLength, &valueLength};

        for (u_int32_t *L: lenList) {
          //We can set the next 4 bytes into the length values, we or each of the values to make 1
          uint8_t bytes[4];
          if (fread(bytes, 1, 4, load_file) != 4) {
            fclose(load_file);
            return {false, "Corrupted Data: " + filename, {}};
          }
          *L = bytes[0] | bytes[1] << 8 | bytes[2] << 16 | bytes[3] << 24;
        }

        //Now obtain the actual data from key and value
        vector<char> key_data(keyLength);
        if (fread(key_data.data(), 1, keyLength, load_file) != keyLength) {
          fclose(load_file);
          return {false, "Corrupted Data: " + filename, {}};
        }
        string key(key_data.begin(), key_data.end());
        vector<uint8_t> value;
        value.resize(valueLength);
        if (fread(value.data(), 1, valueLength, load_file) != valueLength) {
          fclose(load_file);
          return {false, "Corrupted Data: " + filename, {}};
        }

        //Calculate the padding to ensure message length is factor of 4
        uint32_t padding = 4 - ((4 + 8 + keyLength + valueLength) % 4);
        //Used to skip over the padding bytes of the file message
        if (padding > 0 && padding < 4) {
          //Use SEEK_CUR to start at current position to skip padding bytes for consistent reading
          fseek(load_file, padding, SEEK_CUR);
        }

        //Use upsert function to store new key and value
        kv_store->upsert(key, value, [] {
        }, [] {
        });
      } else if (header == "KVD_") {
        u_int32_t keyLength;

        //We can set the next 4 bytes into the length value
        uint8_t bytes[4];
        if (fread(bytes, 1, 4, load_file) != 4) {
          fclose(load_file);
          return {false, "Corrupted Data: " + filename, {}};
        }
        keyLength = bytes[0] | bytes[1] << 8 | bytes[2] << 16 | bytes[3] << 24;

        //Obtain the key data
        vector<char> key_data(keyLength);
        if (fread(key_data.data(), 1, keyLength, load_file) != keyLength) {
          fclose(load_file);
          return {false, "Corrupted Data: " + filename, {}};
        }
        string key(key_data.begin(), key_data.end());

        //Calculate the padding to ensure message length is factor of 4
        uint32_t padding = 4 - ((4 + 4 + keyLength) % 4);
        //Used to skip over the padding bytes of the file message
        if (padding > 0 && padding < 4) {
          //Use SEEK_CUR to start at current position to skip padding bytes for consistent reading
          fseek(load_file, padding, SEEK_CUR);
        }

        //Remove key from the kv_store
        kv_store->remove(key, [] {
        });
      }
    }

    fclose(load_file);
    // Open storage_file for continuation of system after valid load execution
    storage_file = fopen(filename.c_str(), "a");
    return {true, "Loaded: " + filename, {}};
  }
};

/// Create an empty Storage object and specify the file from which it should be
/// loaded.  To avoid exceptions and errors in the constructor, the act of
/// loading data is separate from construction.
///
/// @param fname   The name of the file to use for persistence
/// @param buckets The number of buckets in the hash table
Storage *storage_factory(const std::string &fname, size_t buckets) {
  return new MyStorage(fname, buckets);
}
