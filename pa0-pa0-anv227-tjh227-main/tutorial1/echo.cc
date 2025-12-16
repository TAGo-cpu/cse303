/**
* echo.cc
 *
 * Echo receives text from stdin and writes it to stdout. By running this
 * program with I/O redirection ('>file' to redirect stdout to a file, and
 * '<file' to redirect stdin from a file), it is possible to use this program
 * to stream keystrokes to a file, or to display an existing file similar to
 * the 'cat' command.
 */

#include <cstdio>

int main() {
    // We will read data into this buffer on the stack.
    // It can be any size, but here we use 16 bytes at a time.
    char buffer[16];

    // NB: While it's tempting to use scanf() or cin to read from stdin,
    //     they parse the input and only read one thing (a word, integer, etc).
    //     If we want to read *all* of the user's input exactly, we can't use
    //     something that treats whitespace as a delimiter.
    //
    //     One should NEVER use gets(), because it does not bound how much
    //     data is read. We must always read into a buffer of bounded size.
    //     A much better choice is fgets(), which takes:
    //       - a pointer to a buffer
    //       - the size of the buffer
    //       - a file stream (stdin in this case)

    // NB: fgets() will read at most sizeof(buffer) - 1 bytes,
    //     leaving room for a '\0' terminator so printf-style
    //     functions will work safely.
    //
    // NB: We should check for errors from fgets(), but in this
    //     simple program we ignore them. This is the last time
    //     in this tutorial series we are allowed to ignore errors.
    while (fgets(buffer, sizeof(buffer), stdin)) {
        // NB: This printf is effectively the same as:
        //         fputs(buffer, stdout);
        //
        // NB: We are ignoring the return value from printf().
        //     Later in the tutorial series, we will handle errors.
        printf("%s", buffer);
    }

    return 0;
}