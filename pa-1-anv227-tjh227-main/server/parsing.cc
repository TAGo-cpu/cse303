#include <cassert>
#include <cstring>
#include <iostream>
#include <string>
#include <vector>

#include "../common/constants.h"
#include "../common/contextmanager.h"
#include "../common/err.h"
#include "../common/net.h"

#include "parsing.h"
#include "responses.h"

using namespace std;

/// When a new client connection is accepted, this code will run to figure out
/// what the client is requesting, and to dispatch to the right function for
/// satisfying the request.
///
/// @param sd      The socket on which communication with the client takes place
/// @param storage The Storage object with which clients interact
///
/// @return true if the server should halt immediately, false otherwise
bool parse_request(int sd, Storage *storage) {

    //make sure storage and socket are valid for parsing request
    assert(storage);
    assert(sd >= 0);

    //get the entire request from the socket and place into a vector
    vector<uint8_t> req = reliable_get_to_eof(sd);

    //if the size of the request is less than 16, then there is no way the data is correct as there is no description for the data lengths
    if (req.size() < 16) {
        //error message is sent
        send_reliably(sd, RES_ERR_REQ_FMT);
        return false;
    }

    //the command is stored as a string
    string cmd(req.data(), req.data() + 4);

    //these are to copy each of the lengths for the three values
    uint32_t name_len, pass_len, block_len;
    memcpy(&name_len, req.data() + 4, 4);
    memcpy(&pass_len, req.data() + 8, 4);
    memcpy(&block_len, req.data() + 12, 4);


    //the block will have data be stored as a vector, and the actual values for username, password, and block start from byte 16
    vector<uint8_t> block_data;
    size_t data_start_byte = 16;

    //check again if command is formatted correctly, if the size is less than the total lengths of each argument, then the command format is wrong
    if (req.size() < data_start_byte + name_len + pass_len + block_len) {
        //send the format error message and end the method
        send_reliably(sd, RES_ERR_REQ_FMT);
        return false;
    }

    //utilizing the lengths of each value provided by the command, extract the username, password, and block to their variables
    string user(req.data() + data_start_byte, req.data() + data_start_byte + name_len);
    string pass (req.data() + data_start_byte + name_len, req.data() + data_start_byte + name_len + pass_len);

    //make a blockStart variable rather than input all three lengths for simplicity
    size_t blockStart = data_start_byte + name_len + pass_len;
    block_data.insert(block_data.end(), req.data() + blockStart , req.data() + blockStart + block_len);

    //all possible commands for the system
    vector<string> cmds_str = {REQ_REG, REQ_BYE, REQ_SAV, REQ_SET, REQ_GET, REQ_ALL};
    decltype(handle_reg) *cmds_func[] = {handle_reg, handle_bye, handle_sav,
                                         handle_set, handle_get, handle_all};

    //iterate through each command to run the correct one using the handle function                                         
    for (size_t i = 0; i < cmds_str.size(); ++i) {
        if (cmd == cmds_str[i]) {
            return cmds_func[i](sd, storage, user, pass, block_data);
        }
    }

    //runs when the command was not found meaning it was invalid
    send_reliably(sd, RES_ERR_INV_CMD);
    return false;
}
