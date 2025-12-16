#include <string>

#include "../common/constants.h"
#include "../common/crypto.h"
#include "../common/net.h"

#include "responses.h"

using namespace std;

/// Add the size of a value to a vector as a 4-byte value
///
/// @param res  The vector to add to
/// @param t    The thing whose size should be added
///
/// @tparam T   The type of t
template <class T> void add_size(vector<uint8_t> &res, T t) {
  uint32_t sz = t.size();
  res.insert(res.end(), (uint8_t *)&sz, ((uint8_t *)&sz) + sizeof(sz));
}

/// Add the contents of an iterable to a vector
///
/// @param res  The vector to add to
/// @param t    The thing to add
///
/// @tparam T   The type of t
template <class T> void add_it(vector<uint8_t> &res, T t) {
  res.insert(res.end(), t.begin(), t.end());
}

/// Concatenate a string and a vector of content, in a format that can be sent
/// to the client as a single message.  Most often, this involves a message of
/// RES_OK and content that was returned from a hash table.
///
/// @param msg     A string message to send to the client
/// @param content A vector of content to send to the client
///
/// @return a vector with the correct concatenation of msg and content
vector<uint8_t> build_res(const string &msg, const vector<uint8_t> &content) {
  vector<uint8_t> buf;
  add_it(buf, msg);
  add_size(buf, content);
  add_it(buf, content);
  return buf;
}

/// Respond to an ALL command by generating a list of all the usernames in the
/// Auth table and returning them, one per line.
///
/// @param sd      The socket onto which the result should be written
/// @param storage The Storage object, which contains the auth table
/// @param aeskey  The AES encryption key
/// @param u       The user name associated with the request
/// @param p       The password associated with the request
/// @param req     The unencrypted contents of the request
///
/// @return false, to indicate that the server shouldn't stop
bool handle_all(int sd, Storage *storage, vector<uint8_t> aeskey,
                const std::string &u, const std::string &p,
                const vector<uint8_t> &req) {


  //obtain all the users as a result_t and store into res
  auto res = storage->get_all_users(u, p);
  //validate if the command worked, if not send the error message
  if (!res.succeeded) {
    //encrypt the error message before sending
    vector<uint8_t> encrypted_msg = aes_crypt_msg(aeskey, res.msg, true);
    send_reliably(sd, encrypted_msg);
    return false;
  }

  //store the result string and send back to the client when the command works accordingly, but encrypt before sending
  vector<uint8_t> encrypted_result = aes_crypt_msg(aeskey, build_res(RES_OK, res.data), true);
  send_reliably(sd, encrypted_result);
  return false;
}

/// Respond to a SET command by putting the provided data into the Auth table
///
/// @param sd      The socket onto which the result should be written
/// @param storage The Storage object, which contains the auth table
/// @param aeskey  The AES encryption key
/// @param u       The user name associated with the request
/// @param p       The password associated with the request
/// @param req     The unencrypted contents of the request
///
/// @return false, to indicate that the server shouldn't stop
bool handle_set(int sd, Storage *storage, vector<uint8_t> aeskey,
                const std::string &u, const std::string &p,
                const vector<uint8_t> &req) {

  //checks if it is at least 4 bytes to validate that it at least has the length of the content
  if (req.size() < 4) {
    //now implements encryption to send back to the client
    vector<uint8_t> encrypted_msg = aes_crypt_msg(aeskey, RES_ERR_REQ_FMT, true);
    send_reliably(sd, encrypted_msg);
    return false;
  }

  //get the actual value from the little endian value for the length of the content
  uint32_t data_len = req[0] | (req[1]<<8) | (req[2]<<16) | (req[3]<<24);

  //if the content is less than 4 + length, then there is something missing making it a format error
  if (req.size() < data_len + 4) {
    //the format error message is sent using encryption
    vector<uint8_t> encrypted_msg = aes_crypt_msg(aeskey, RES_ERR_REQ_FMT, true);
    send_reliably(sd, encrypted_msg);
    return false;
  }

  //now extract the actual content to a vector
  vector<uint8_t> content(req.begin() + 4, req.begin() + data_len + 4);

  //now call the storage method to set the user data
  auto res = storage->set_user_data(u, p, content);

  //now call the storage method to set the user data
  if (!res.succeeded) {
    //make sure to encrypt before sending the message error
    vector<uint8_t> encrypted_msg = aes_crypt_msg(aeskey, res.msg, true);
    send_reliably(sd, encrypted_msg);
    return false;
  }

  //when the set method works, return the formatted vector to the client
  vector<uint8_t> encrypted_output = aes_crypt_msg(aeskey, RES_OK, true);
  send_reliably(sd, encrypted_output);
  return false;
}

/// Respond to a GET command by getting the data for a user
///
/// @param sd      The socket onto which the result should be written
/// @param storage The Storage object, which contains the auth table
/// @param aeskey  The AES encryption key
/// @param u       The user name associated with the request
/// @param p       The password associated with the request
/// @param req     The unencrypted contents of the request
///
/// @return false, to indicate that the server shouldn't stop
bool handle_get(int sd, Storage *storage, vector<uint8_t> aeskey,
                const std::string &u, const std::string &p,
                const vector<uint8_t> &req) {

  //checks if it is at least 4 bytes to validate that it at least has the length of the content
  if (req.size() < 4) {
    vector<uint8_t> encrypted_msg = aes_crypt_msg(aeskey, RES_ERR_REQ_FMT, true);
    send_reliably(sd, encrypted_msg);
    return false;
  }

  //get the actual value from the little endian value for the length of the content
  uint32_t data_len = req[0] | (req[1]<<8) | (req[2]<<16) | (req[3]<<24);

  //if the content is less than 4 + length, then there is something missing making it a format error
  if (req.size() < data_len + 4){
    //encrypt error message, then send it
    vector<uint8_t> encrypted_msg = aes_crypt_msg(aeskey, RES_ERR_REQ_FMT, true);
    send_reliably(sd, encrypted_msg);
    return false;
  }

  //get the actual username as a string from the content
  string getname(req.begin() + 4, req.begin() + data_len + 4);

  //get the data from the user and store into res
  auto res = storage->get_user_data(u, p, getname);

  //check if the method succeeded, if not return the error message
  if (!res.succeeded) {
    //encrypt the error message
    vector<uint8_t> encrypted_msg = aes_crypt_msg(aeskey, res.msg, true);
    send_reliably(sd, encrypted_msg);
    return false;
  }

  //return the valid message and data of user when the command is successful
  vector<uint8_t> encrypted_response = aes_crypt_msg(aeskey, build_res(RES_OK, res.data), true);
  send_reliably(sd, encrypted_response);
  return false;
}

/// Respond to a REG command by trying to add a new user
///
/// @param sd      The socket onto which the result should be written
/// @param storage The Storage object, which contains the auth table
/// @param aeskey  The AES encryption key
/// @param u       The user name associated with the request
/// @param p       The password associated with the request
/// @param req     The unencrypted contents of the request
///
/// @return false, to indicate that the server shouldn't stop
bool handle_reg(int sd, Storage *storage, vector<uint8_t> aeskey,
                const std::string &u, const std::string &p,
                const vector<uint8_t> &req) {

  //check the length of the username and password, make sure they do next exceed 32 bytes, if so return a format error message
  if (u.length() > LEN_UNAME || p.length() > LEN_PASSWORD) {
    vector<uint8_t> encrypted_msg = aes_crypt_msg(aeskey, RES_ERR_REQ_FMT, true);
    send_reliably(sd, encrypted_msg);
    return false;
  }

  //store the result tuple of the new user into res
  auto res = storage->add_user(u, p);

  //if adding the user was unsuccessful, print the error message
  if (!res.succeeded) {
    //make sure to encrypt message before sending
    vector<uint8_t> encrypted_msg = aes_crypt_msg(aeskey, res.msg, true);
    send_reliably(sd, encrypted_msg);
    return false;
  }

  //if adding the user was successful, let the client know
  vector<uint8_t> encrypted_output = aes_crypt_msg(aeskey, RES_OK, true);
  send_reliably(sd, encrypted_output);
  return false;
}

/// In response to a request for a key, do a reliable send of the contents of
/// the pubfile
///
/// @param sd The socket on which to write the pubfile
/// @param pubfile A vector consisting of pubfile contents
///
/// @return false, to indicate that the server shouldn't stop
bool handle_key(int sd, const vector<uint8_t> &pubfile) {
  //uses the reliable method to send contents of pubfile
  send_reliably(sd, pubfile);
  return false;
}

/// Respond to a BYE command by returning false, but only if the user
/// authenticates
///
/// @param sd      The socket onto which the result should be written
/// @param storage The Storage object, which contains the auth table
/// @param aeskey  The AES encryption key
/// @param u       The user name associated with the request
/// @param p       The password associated with the request
/// @param req     The unencrypted contents of the request
///
/// @return true, to indicate that the server should stop, or false on an error
bool handle_bye(int sd, Storage *storage, vector<uint8_t> aeskey,
                const std::string &u, const std::string &p,
                const vector<uint8_t> &req) {

  //store the value of res from the authenticate function
  auto res = storage->auth(u, p);

    //if there is an error from the authenticate function, send the error message and return false
  if (!res.succeeded) {
    //make sure to encrypt message before sending
    vector<uint8_t> encrypted_msg = aes_crypt_msg(aeskey, res.msg, true);
    send_reliably(sd, encrypted_msg);
    return false;
  }

  //return the successful message and end the client by returning true
  vector<uint8_t> encrypted_output = aes_crypt_msg(aeskey, RES_OK, true);
  send_reliably(sd, encrypted_output);
  return true;
}

/// Respond to a SAV command by persisting the file, but only if the user
/// authenticates
///
/// @param sd      The socket onto which the result should be written
/// @param storage The Storage object, which contains the auth table
/// @param aeskey  The AES encryption key
/// @param u       The user name associated with the request
/// @param p       The password associated with the request
/// @param req     The unencrypted contents of the request
///
/// @return false, to indicate that the server shouldn't stop
bool handle_sav(int sd, Storage *storage, vector<uint8_t> aeskey,
                const std::string &u, const std::string &p,
                const vector<uint8_t> &req) {

  //first is to authenticate the user
  auto res = storage->auth(u, p);

  //if the authentication is not successful, return the error message to the client
  if (!res.succeeded) {
    //make sure to encrypt message before sending
    vector<uint8_t> encrypted_msg = aes_crypt_msg(aeskey, res.msg, true);
    send_reliably(sd, encrypted_msg);
    return false;
  }

  //now run the command to save the file because the authentication was successful
  auto save_res = storage->save_file();

  //if the saving of the file is not successful, return the error message
  if (!save_res.succeeded) {
    vector<uint8_t> encrypted_msg = aes_crypt_msg(aeskey, save_res.msg, true);
    send_reliably(sd, encrypted_msg);
    return false;
  }

  //return the successful message to the client and end the method
  vector<uint8_t> encrypted_output = aes_crypt_msg(aeskey, RES_OK, true);
  send_reliably(sd, encrypted_output);
  return false;
}