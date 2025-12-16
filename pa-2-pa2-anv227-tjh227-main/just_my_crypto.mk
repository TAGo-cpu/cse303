# Build a client and server using only the student's my_crypto.cc

# The executables will have the suffix .exe
EXESUFFIX = exe

# Names for building the client:
CLIENT_MAIN     = client
CLIENT_CXX      = 
CLIENT_COMMON   = crypto
CLIENT_PROVIDED = err file net client requests

# Names for building the server
SERVER_MAIN     = server
SERVER_CXX      = 
SERVER_COMMON   = crypto
SERVER_PROVIDED = err file net server responses parsing my_storage \
                  sequentialmap_factories

# Pull in the common build rules
include common.mk
