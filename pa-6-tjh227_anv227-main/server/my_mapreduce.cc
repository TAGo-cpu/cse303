#include <iostream>
#include <math.h>
#include <string>
#include <sys/wait.h>
#include <unistd.h>
#include <vector>

#include <linux/seccomp.h>
#include <sys/prctl.h>

#include "../common/constants.h"
#include "../common/contextmanager.h"

#include "functable.h"
#include "map.h"
#include "storage.h"

using namespace std;

//Need to use sunlab :(


/// Helper function that is executed by child created in my_invoke_mr
/// @param in_fd       The input file descriptor to read pipe from parent
/// @param out_fd      The output file descriptor to write from the child process
/// @param mapper      Map function used from the so file
/// @param reducer     Reduce function used from the so file
bool child_mr(int in_fd, int out_fd, map_func mapper, reduce_func reducer) {

    vector<pair<string, vector<uint8_t>>> kv_pairs;
    vector<vector<uint8_t>> map_results;
    //In the child we need to read from the pipe to get the KV pairs from the parent allowing us to "sandbox"

    //We need to read in the pairs
    while (true) {
      uint32_t keyLen;

      if (read(in_fd, &keyLen, sizeof(keyLen)) != sizeof(keyLen)) {
        return false;
      }

      //if the length sent is 0 parent sent done and we can stop looping
      if (keyLen == 0)
        break;

      //If not we need to read the key and value length + val

      string key(keyLen, '\0');
      if (read(in_fd, &key[0], keyLen) != keyLen) {
        return false;
      }

      uint32_t valLen;
      if (read(in_fd, &valLen, sizeof(valLen)) != sizeof(valLen)) {
        return false;
      }

      vector<uint8_t> val(valLen);
      if (read(in_fd, &val[0], valLen) != valLen) {
         return false;
      }

      kv_pairs.emplace_back(key, val);
    }

    //Iterate through each kv pair
    for (auto &kv : kv_pairs) {
      map_results.push_back(mapper(kv.first, kv.second));
    }

    //Once map has run we need to reduce
    vector<uint8_t> finalRes = reducer(map_results);
    uint32_t finalLen = finalRes.size();


    //Write the size and data back to the parent for reading then return
    if (write(out_fd, &finalLen, sizeof(finalLen)) != sizeof(finalLen)) {
      return false;
    }
    if (write(out_fd, &finalRes[0], finalRes.size()) != static_cast<ssize_t>(finalRes.size())) {
      return false;
    }
    return true;
  }

/// Register a .so with the function table
///
/// @param user       The name of the user who made the request
/// @param pass       The password for the user, used to authenticate
/// @param mrname     The name to use for the registration
/// @param so         The .so file contents to register
/// @param admin_name The name of the admin user
/// @param funcs      A pointer to the function table
///
/// @return A result tuple, as described in storage.h
result_t my_register_mr(const string &user, const string &mrname,
                        const vector<uint8_t> &so,
                        const std::string &admin_name, FuncTable *funcs) {
  // Note: You can assume the user provided a valid password

  //Since we know the user provided a valid password here we dont need auth, just to verify admin
  if (user != admin_name)
    return {false, RES_ERR_LOGIN, {}};

  //Register_mr returns a status message we just need to handle it and return
  string statusMSG = funcs->register_mr(mrname, so);
  if (statusMSG != RES_OK) {
    return {false, statusMSG, {}};
  }

  return {true, RES_OK, {}};
};

/// Run a map/reduce on all the key/value tuples of the kv_store
///
/// @param user       The name of the user who made the request
/// @param mrname     The name of the map/reduce functions to use
/// @param admin_name The name of the admin user
/// @param funcs      A pointer to the function table
/// @param kv_store   A pointer to the Map holding the key/value store
///
/// @return A result tuple, as described in storage.h
result_t my_invoke_mr(const string &user, const string &mrname,
                      const std::string &admin_name, FuncTable *funcs,
                      Map<string, vector<uint8_t>> *kv_store) {
  // Note: You can assume the user provided a valid password

  //Get and verify neither are nullptr
  std::pair<map_func, reduce_func> mr = funcs->get_mr(mrname);
  if (mr.first == nullptr || mr.second == nullptr)
    return {false, RES_ERR_FUNC, {}};

  //Need to create 2 pipe channels, to child and to parent.
  // 0 - read
  // 1 - write
  int tp[2];
  int tc[2];

  if (pipe(tp) == -1 || pipe(tc) == -1) {
    //pipe error
    return {false, RES_ERR_SERVER, {}};
  }

  pid_t pid = fork();

  if (pid < 0) {
    //For error
    return {false, RES_ERR_SERVER, {}};
  }

  if (pid == 0) {
    //Child
    //Close respective FP of the pipe for each
    close(tp[0]);
    close(tc[1]);


    // First set up seccomp for child process

    int err = prctl(PR_SET_SECCOMP, SECCOMP_MODE_STRICT);
    if (err != 0) {
      //failed
      _exit(err);
    }

    // Use child helper function to run child process and verify if it executed properly
    bool check = child_mr(tc[0], tp[1], mr.first, mr.second);

    close(tc[0]);
    close(tp[1]);

    if (check) {
      _exit(0);
    } else {
      _exit(1);
    }
  }

    if (pid > 0) {
      //Parent
      //Close respective FP of the pipe for each
      close(tp[1]);
      close(tc[0]);

      //Need a contect manager to close the other 2
      ContextManager closeFDS([&]() {
        close(tp[0]);
        close(tc[1]);
      });

      //Context manager will ensure that waitpid is called if the parent
      //ever goes out of scope ensuring the child gets reaped
      ContextManager autoReap([&]() {
        waitpid(pid, nullptr, 0);
      });

      bool writeErr = false;
      //From the entry we need to send the KV to the child
      kv_store->do_all_readonly([&](const string &key, const vector<uint8_t> &val) {
        //format for sending
        // len(@k).@k.len(@v).@v
        // uint32_t for length

        uint32_t keyLen = key.size();
        uint32_t valLen = val.size();

        if (write(tc[1], &keyLen, sizeof(uint32_t)) != sizeof(uint32_t))
          writeErr = true;

        if (write(tc[1], key.data(), keyLen) != keyLen)
          writeErr = true;

        if (write(tc[1], &valLen, sizeof(uint32_t)) != sizeof(uint32_t))
          writeErr = true;

        if (write(tc[1], val.data(), valLen) != valLen)
          writeErr = true;

      }, [](){});


      //Once we are done we can signal to the child that we are done sending and it can process
      uint32_t zero = 0;
      if (write(tc[1], &zero, sizeof(uint32_t)) != sizeof(uint32_t))
        writeErr = true;

      if (writeErr)
        return {false, RES_ERR_SERVER, {}};

      //This is the last thing we need to send so we can close the pipe
      close(tc[1]);

      //Then we need to read back from the child
      uint32_t resSize;
      if (read(tp[0], &resSize, sizeof(uint32_t)) != sizeof(uint32_t))
        return {false, RES_ERR_SERVER, {}};

      //alloc vector and read data in
      vector<uint8_t> resData(resSize);
      if (read(tp[0], &resData[0], resSize) != resSize)
        return {false, RES_ERR_SERVER, {}};

      return {true, RES_OK, resData};
    }


    return {false, RES_ERR_UNIMPLEMENTED, {}};
  }


