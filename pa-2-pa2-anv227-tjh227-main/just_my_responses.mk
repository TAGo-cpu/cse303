# Build a client and server using only the student's responses.cc

# The executables will have the suffix .exe
EXESUFFIX = exe

# Names for building the client:
CLIENT_MAIN     = client
CLIENT_CXX      = 
CLIENT_COMMON   = 
CLIENT_PROVIDED = client requests crypto err file net

# Names for building the server
SERVER_MAIN     = server
SERVER_CXX      = responses
SERVER_COMMON   = 
SERVER_PROVIDED = server parsing sequentialmap_factories my_storage \
                  crypto err file net

# Pull in the common build rules
include common.mk
