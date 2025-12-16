#include <cstring>
#include <iostream>
#include <string>
#include <vector>
#include <fstream>

#include "../common/constants.h"
#include "../common/contextmanager.h"
#include "../common/crypto.h"
#include "../common/err.h"
#include "../common/net.h"

#include "parsing.h"
#include "responses.h"

using namespace std;
/// Helper method to check if the provided block of data is a kblock
///
/// @param block The block of data
///
/// @return true if it is a kblock, false otherwise
bool is_kblock(vector<uint8_t> &block) {

    //will check if it is properly 256 bytes like a kblock should be
    if (block.size() != LEN_RKBLOCK) {
        return false;
    }

    //use this string to check if it starts with "KEY_"
    string key_check(block.begin(), block.begin() + 4);

    //checks if the block starts with proper values and returns true, returns false otherwise
    if (key_check == REQ_KEY) {
        return true;
    }
    else {
        return false;
    }
}


/// When a new client connection is accepted, this code will run to figure out
/// what the client is requesting, and to dispatch to the right function for
/// satisfying the request.
///
/// @param sd      The socket on which communication with the client takes place
/// @param pri     The private key used by the server
/// @param pub     The public key file contents, to possibly send to the client
/// @param storage The Storage object with which clients interact
///
/// @return true if the server should halt immediately, false otherwise
bool parse_request(int sd, EVP_PKEY *pri, const vector<uint8_t> &pub,
                   Storage *storage) {


    //first create a block for the 256 byte request
    vector<uint8_t> block(LEN_RKBLOCK);

    //check if the number of bytes is properly 256 for the request of a key or RSA encrypted block
    if (reliable_get_to_eof_or_n(sd, block.begin(), LEN_RKBLOCK) != LEN_RKBLOCK) {
        send_reliably(sd, RES_ERR_XMIT);
        return false;
    }

    //validate if it is a key the request is asking for and if so return the pub with key contents
    if (is_kblock(block)) {
        send_reliably(sd, pub);
        return false;
    }

    //now that the key request has been verified, we can move onto the other possible requests

    //decrypt the block as rblock
    vector<uint8_t> rblock = rsa_decrypt(pri, block);
    //error checking to see if rblock has been properly decrypted
    if (rblock.empty()) {
        send_reliably(sd, RES_ERR_CRYPTO);
        return false;
    }


    //same check as from PA1, make sure the size is the minimum number of bytes for all parameters
    //this includes the command, aes key, user length, password length, and block length
    if (rblock.size() < 4 + 48 + 4 + 4 + 4) {
        send_reliably(sd, RES_ERR_REQ_FMT);
        return false;
    }

    //store command as a string
    string cmd(rblock.data(), rblock.data() + 4);

    //store aes key as a string
    vector<uint8_t> aes_key(rblock.begin() + 4, rblock.begin() + 4 + 48);

    //obtain the lengths of the other paramters
    uint32_t name_len, pass_len, block_len;
    memcpy(&name_len, rblock.data() + 4 + 48, 4);
    memcpy(&pass_len, rblock.data() + 4 + 48 + 4, 4);
    memcpy(&block_len, rblock.data() + 4 + 48 + 8, 4);


    //starting point in bytes for where the data actual starts
    size_t data_start_byte = 4 + 48 + 12;

    //check again if command is formatted correctly, if the size is less than the total lengths of each argument, then the command format is wrong
    //only checks with length of user and password because those are the minimum cases without a block
    if (rblock.size() < data_start_byte + name_len + pass_len) {
        //send the format error message and end the method
        send_reliably(sd, RES_ERR_REQ_FMT);
        return false;
    }

    //utilizing the lengths of each value provided by the command, extract the username and password
    string user(rblock.data() + data_start_byte, rblock.data() + data_start_byte + name_len);
    string pass(rblock.data() + data_start_byte + name_len, rblock.data() + data_start_byte + name_len + pass_len);

    vector<uint8_t> block_data;

    //now check if there is a block with the the payload data exists, block will be 0 otherwise for certain requests
    if (block_len > 0) {

        //check if the block size is actually the block_len is given in the earlier request
        vector<uint8_t> encrypted_block(block_len);
        if (reliable_get_to_eof_or_n(sd, encrypted_block.begin(), block_len) != (int) block_len) {
            send_reliably(sd, RES_ERR_XMIT);
            return false;
        }

        //the block size is correct so now the data is decrypted using the aes method
        block_data = aes_crypt_msg(aes_key, encrypted_block, false);
        if (block_data.empty()) {
            send_reliably(sd, RES_ERR_CRYPTO);
            return false;
        }
    }

    //all possible commands for the system
    vector<string> cmds_str = {REQ_REG, REQ_BYE, REQ_SAV, REQ_SET, REQ_GET, REQ_ALL};
    decltype(handle_reg) *cmds_func[] = {handle_reg, handle_bye, handle_sav,
                                         handle_set, handle_get, handle_all};

    //iterate through each command to run the correct one using the handle function
    for (size_t i = 0; i < cmds_str.size(); ++i) {
        if (cmd == cmds_str[i]) {
            return cmds_func[i](sd, storage, aes_key, user, pass, block_data);
        }
    }

    //runs when the command was not found, meaning it was invalid
    send_reliably(sd, RES_ERR_INV_CMD);
    return false;
}
