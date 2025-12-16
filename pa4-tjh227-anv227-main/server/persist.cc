#include <unistd.h>
#include <cstdio>
#include <cstring>
#include <vector>
#include <string>
#include <cstdint>
#include "persist.h"

using namespace std;

/// Atomically add an incremental update message to the open file
///
/// This variant puts a delimiter, a string, two vectors, and a zero into the
/// file.
///
/// @param logfile The file to write into
/// @param delim   The 8-byte string that starts the log entry
/// @param s       The string to add to the message
/// @param v1      The first vector to add to the message
/// @param v2      The second vector to add to the message
void log_svv0(FILE *logfile, const string &delim, const string &s,
              const vector<uint8_t> &v1, const vector<uint8_t> &v2) {

    //format.h states each parameter is 4 bytes so uint32_t is used to get the lengths
    //lengths of each variable are stored in format to write
    uint32_t s_len = s.size();
    uint32_t v1_len = v1.size();
    uint32_t v2_len = v2.size();


    //4 bytes for all length values and delimiter as well as actual lengths for the message
    size_t content_len = 20 + s_len + v1_len + v2_len;

    //calculate the padding to ensure message length is factor of 4
    int padding = 4 - (int) content_len % 4;
    //if padding = 4 that means it was divisible by 0 so set to 0 for no padding
    if (padding == 4) {
        padding = 0;
    }

    //vector to store the update message to write
    vector<uint8_t> update_mes;

    //first insert delim and then all the lengths including the length of 0
    update_mes.insert(update_mes.end(), delim.begin(), delim.begin() + 4);
    update_mes.insert(update_mes.end(), (uint8_t*)&s_len, (uint8_t*)&s_len + 4);
    update_mes.insert(update_mes.end(), (uint8_t*)&v1_len, (uint8_t*)&v1_len + 4);
    update_mes.insert(update_mes.end(), (uint8_t*)&v2_len, (uint8_t*)&v2_len + 4);
    //insert 4 bytes of 0 into message
    for (int i = 0; i < 4; ++i) {
        update_mes.push_back(0);
    }
    //store all data into the message after the lengths
    update_mes.insert(update_mes.end(), s.begin(), s.end());
    update_mes.insert(update_mes.end(), v1.begin(), v1.end());
    update_mes.insert(update_mes.end(), v2.begin(), v2.end());

    //insert padded values into message
    for (int i = 0; i < padding; ++i) {
        update_mes.push_back(0);
    }

    //write the update message into the file
    fwrite(update_mes.data(), 1, update_mes.size(), logfile);

    //ensure all data reaches disk for storage persistence
    fflush(logfile);
    fsync(fileno(logfile));
}

/// Atomically add an incremental update message to the open file
///
/// This variant puts a delimiter, a string, and a vector into the file.
///
/// @param logfile The file to write into
/// @param delim   The 8-byte string that starts the log entry
/// @param s1      The string to add to the message
/// @param v1      The vector to add to the message
void log_sv(FILE *logfile, const string &delim, const string &s1,
            const vector<uint8_t> &v1) {

    //format.h states each parameter is 4 bytes so uint32_t is used to get the lengths
    //lengths of each variable are stored in format to write
    uint32_t s1_len = s1.size();
    uint32_t v1_len = v1.size();

    //4 bytes for all length values and delimiter as well as actual lengths for the message
    size_t content_len = 12 + s1_len + v1_len;

    //calculate the padding to ensure message length is factor of 4
    int padding = 4 - (int) content_len % 4;
    //if padding = 4 that means it was divisible by 0 so set to 0 for no padding
    if (padding == 4) {
        padding = 0;
    }

    //vector to store the update message to write
    vector<uint8_t> update_mes;
    //first insert delim and then all the lengths including the length of 0
    update_mes.insert(update_mes.end(), delim.begin(), delim.begin() + 4);
    update_mes.insert(update_mes.end(), (uint8_t*)&s1_len, (uint8_t*)&s1_len + 4);
    update_mes.insert(update_mes.end(), (uint8_t*)&v1_len, (uint8_t*)&v1_len + 4);

    //store s1 and v1 data
    update_mes.insert(update_mes.end(), s1.begin(), s1.end());
    update_mes.insert(update_mes.end(), v1.begin(), v1.end());

    //insert padded values into message
    for (int i = 0; i < padding; ++i) {
        update_mes.push_back(0);
    }

    //write the update message into the file
    fwrite(update_mes.data(), 1, update_mes.size(), logfile);

    //ensure all data reaches disk for storage persistence
    fflush(logfile);
    fsync(fileno(logfile));
}

/// Atomically add an incremental update message to the open file
///
/// This variant puts a delimiter and a string into the file
///
/// @param logfile The file to write into
/// @param delim   The 8-byte string that starts the log entry
/// @param s1      The string to add to the message
void log_s(FILE *logfile, const string &delim, const string &s1) {

    //format.h states each parameter is 4 bytes so uint32_t is used to get the lengths
    //lengths of each variable are stored in format to write
    uint32_t s1_len = s1.size();

    //4 bytes for s1 & delimiter as well as s1 length
    size_t content_len = 8 + s1_len;

    //calculate the padding to ensure message length is factor of 4
    int padding = 4 - (int) content_len % 4;
    //if padding = 4 that means it was divisible by 0 so set to 0 for no padding
    if (padding == 4) {
        padding = 0;
    }

    //vector to store the update message to write
    vector<uint8_t> update_mes;
    //first insert delim and then s1 length
    update_mes.insert(update_mes.end(), delim.begin(), delim.begin() + 4);
    update_mes.insert(update_mes.end(), (uint8_t*)&s1_len, (uint8_t*)&s1_len + 4);

    //store actual s1 data
    update_mes.insert(update_mes.end(), s1.begin(), s1.end());

    //insert padded values into message
    for (int i = 0; i < padding; ++i) {
        update_mes.push_back(0);
    }

    //write the update message into the file
    fwrite(update_mes.data(), 1, update_mes.size(), logfile);

    //ensure all data reaches disk for storage persistence
    fflush(logfile);
    fsync(fileno(logfile));
}