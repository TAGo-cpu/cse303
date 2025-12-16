#include <cassert>
#include <iostream>
#include <string>

#include "../common/constants.h"
#include "../common/net.h"

#include "responses.h"

using namespace std;

/// Helper function to add the size of a value to a vector as a little-endian 4-byte value
///
/// @param res  The vector to add to
/// @param t    The thing whose size should be added
///
/// @tparam T   The type of t
template <class T> void add_size(vector<uint8_t> &res, T t) {
    
    // for loop to iterate through each byte of the 4 byte value
    for(int i = 0; i < 4; i++){
        //iterate through each of the four bytes, mask the irrelavant bytes and store into vector
        res.push_back((t >> (i * 8)) & 0xFF);
    }

}

/// Helper function to add the contents of an iterable to a vector
///
/// @param res  The vector to add to
/// @param t    The thing to add
///
/// @tparam T   The type of t
template <class T> void add_it(vector<uint8_t> &res, T t) {
    // for loop to go through each element to store in the vector
    for (const auto& element : t){
        res.push_back(element);
    }
}

/// Helper function to concatenate a string and a vector of content, 
/// in a format that can be sent to the client as a single message.  
/// Most often, this involves a message of
/// RES_OK and content that was returned from a hash table.
///
/// @param msg     A string message to send to the client
/// @param content A vector of content to send to the client
///
/// @return a vector with the correct concatenation of msg and content
vector<uint8_t> build_res(const string &msg, const vector<uint8_t> &content) {
    
    assert(msg.length() > 0);
    //vector that will be used to store the result
    vector<uint8_t> res;

    //store the command first in the vector
    add_it(res, msg);

    //make sure there is content and if so, send the values in the correct method of size of the content then the actual content
    if(!content.empty()){
        add_size(res, content.size());
        add_it(res, content);
    }

    //return the message
    return res;
}

/// Helper function to send a message format error
///
/// @param sd  The socket onto which the result should be written
///
/// @return false, to indicate that the server shouldn't stop
bool send_err_msg_format(int sd) {

    //return the message format error using the send_reliably method
    send_reliably(sd, RES_ERR_REQ_FMT);

    //keep the client running
    return false;
}

/// Respond to an ALL command by generating a list of all the usernames in the
/// Auth table and returning them, one per line.
///
/// @param sd      The socket onto which the result should be written
/// @param storage The Storage object, which contains the auth table
/// @param u       The user name associated with the request
/// @param p       The password associated with the request
/// @param req     The unencrypted contents of the request
///
/// @return false, to indicate that the server shouldn't stop
bool handle_all(int sd, Storage *storage, const std::string &u, 
                const std::string &p, const vector<uint8_t> &req) {
  
    // NB: These asserts are to prevent compiler warnings
    assert(sd);
    assert(storage);
    assert(u.length() > 0);
    assert(p.length() > 0);

    //obtain all the users as a result_t and store into res
    auto res = storage->get_all_users(u, p);
    //validate if the command worked, if not send the error message
    if (!res.succeeded) {
        send_reliably(sd, vector<uint8_t>(res.msg.begin(), res.msg.end()));
        return false;
    }

    //store the result string and send back to the client when the command works accordingly
    vector<uint8_t> result = build_res(RES_OK, res.data);
    send_reliably(sd, result);
    return false;
}

/// Respond to a SET command by putting the provided data into the Auth table
///
/// @param sd      The socket onto which the result should be written
/// @param storage The Storage object, which contains the auth table
/// @param u       The user name associated with the request
/// @param p       The password associated with the request
/// @param req     The contents of the request
///
/// @return false, to indicate that the server shouldn't stop
bool handle_set(int sd, Storage *storage,
                const std::string &u, const std::string &p,
                const vector<uint8_t> &req) {

    // NB: These asserts are to prevent compiler warnings
    assert(sd);
    assert(storage);
    assert(u.length() > 0);
    assert(p.length() > 0);
    assert(req.size() > 0);

    //checks if it is at least 4 bytes to validate that it at least has the length of the content
    if (req.size() < 4) {
        return send_err_msg_format(sd);
    }
    
    //get the actual value from the little endian value for the length of the content
    uint32_t data_len = req[0] | (req[1]<<8) | (req[2]<<16) | (req[3]<<24);

    //if the content is less than 4 + length, then there is something missing making it a format error
    if (req.size() < data_len + 4) {
        return send_err_msg_format(sd);
    }
    
    //now extract the actual content to a vector
    vector<uint8_t> content(req.begin() + 4, req.begin() + data_len + 4);

    //now call the storage method to set the user data
    auto res = storage->set_user_data(u, p, content);
    //if the command did not work, reutnr the error message
    if (!res.succeeded) {
        send_reliably(sd, vector<uint8_t>(res.msg.begin(), res.msg.end()));
        return false;
    }

    //when the set method works, return the formatted vector to the client
    vector<uint8_t> output = build_res(RES_OK, {});
    send_reliably(sd, output);
    return false;
}

/// Respond to a GET command by getting the data for a user
///
/// @param sd      The socket onto which the result should be written
/// @param storage The Storage object, which contains the auth table
/// @param u       The user name associated with the request
/// @param p       The password associated with the request
/// @param req     The contents of the request
///
/// @return false, to indicate that the server shouldn't stop
bool handle_get(int sd, Storage *storage,
                const std::string &u, const std::string &p,
                const vector<uint8_t> &req) {

    // NB: These asserts are to prevent compiler warnings
    assert(sd);
    assert(storage);
    assert(u.length() > 0);
    assert(p.length() > 0);
    assert(req.size() > 0);

    //checks if it is at least 4 bytes to validate that it at least has the length of the content
    if (req.size() < 4) {
        return send_err_msg_format(sd);
    }

    //get the actual value from the little endian value for the length of the content
    uint32_t data_len = req[0] | (req[1]<<8) | (req[2]<<16) | (req[3]<<24);

    //if the content is less than 4 + length, then there is something missing making it a format error
    if (req.size() < data_len + 4){
        return send_err_msg_format(sd);
    }

    //get the actual username as a string from the content
    string getname(req.begin() + 4, req.begin() + data_len + 4);
    
    //get the data from the user and store into res
    auto res = storage->get_user_data(u, p, getname);

    //check if the method succeeded, if not return the error message
    if (!res.succeeded) {
        send_reliably(sd, vector<uint8_t>(res.msg.begin(), res.msg.end()));
        return false;
    }

    //return the valid message and data of user when the command is successful
    send_reliably(sd, build_res(RES_OK, res.data));
    return false;

    
}

/// Respond to a REG command by trying to add a new user
///
/// @param sd      The socket onto which the result should be written
/// @param storage The Storage object, which contains the auth table
/// @param u       The user name associated with the request
/// @param p       The password associated with the request
/// @param req     The contents of the request
///
/// @return false, to indicate that the server shouldn't stop
bool handle_reg(int sd, Storage *storage,
                const std::string &u, const std::string &p,
                const vector<uint8_t> &req) {
    
    // NB: These asserts are to prevent compiler warnings
    assert(sd);
    assert(storage);
    assert(u.length() > 0);
    assert(p.length() > 0);

    //check the length of the username and password, make sure they do next exceed 32 bytes, if so return a format error message
    if (u.length() > 32 || p.length() > 32) {
        return send_err_msg_format(sd);
    }

    //store the result tuple of the new user into res
    auto res = storage->add_user(u, p);
    
    //if adding the user was unsuccessful, print the error message
    if (!res.succeeded) {
        send_reliably(sd, vector<uint8_t>(res.msg.begin(), res.msg.end()));
        return false;
    }

    //if adding the user was successful, let the client know
    send_reliably(sd, build_res(RES_OK, {}));
    return false;
}

/// Respond to a BYE command by returning false, but only if the user
/// authenticates
///
/// @param sd      The socket onto which the result should be written
/// @param storage The Storage object, which contains the auth table
/// @param u       The user name associated with the request
/// @param p       The password associated with the request
/// @param req     The contents of the request
///
/// @return true, to indicate that the server should stop, or false on an error
bool handle_bye(int sd, Storage *storage,
                const std::string &u, const std::string &p,
                const vector<uint8_t> &req) {
  
    // NB: These asserts are to prevent compiler warnings
    assert(sd);
    assert(storage);
    assert(u.length() > 0);
    assert(p.length() > 0);

    //store the value of res from the authenticate function
    auto res = storage->auth(u, p);

    //if there is an error from the authenticate function, send the error message and return false
    if (!res.succeeded) {
        send_reliably(sd, vector<uint8_t>(res.msg.begin(), res.msg.end()));
        return false; 
    }

    //return the successful message and end the client by returning true
    vector<uint8_t> output = build_res(RES_OK, {});
    send_reliably(sd, output);
    return true;  
}

/// Respond to a SAV command by persisting the file, but only if the user
/// authenticates
///
/// @param sd      The socket onto which the result should be written
/// @param storage The Storage object, which contains the auth table
/// @param u       The user name associated with the request
/// @param p       The password associated with the request
/// @param req     The contents of the request
///
/// @return false, to indicate that the server shouldn't stop
bool handle_sav(int sd, Storage *storage,
                const std::string &u, const std::string &p,
                const vector<uint8_t> &req) {

    // NB: These asserts are to prevent compiler warnings
    assert(sd);
    assert(storage);
    assert(u.length() > 0);
    assert(p.length() > 0);
    
    //first is to authenticate the user
    auto res = storage->auth(u, p);
    //if the authentication is not successful, return the error message to the client
    if (!res.succeeded) {
        send_reliably(sd, vector<uint8_t>(res.msg.begin(), res.msg.end()));
        return false;
    }

    //now run the command to save the file because the authentication was successful
    auto save_res = storage->save_file();
    //if the saving of the file is not successful, return the error message
    if (!save_res.succeeded) {
        send_reliably(sd, vector<uint8_t> (res.msg.begin(), res.msg.end()));
        return false;
    }

    //return the successful message to the client and end the method
    vector<uint8_t> output = build_res(RES_OK, {});
    send_reliably(sd, output);
    return false;  
}