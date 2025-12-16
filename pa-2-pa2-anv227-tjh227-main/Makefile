# Build a client and server using the student's files

# The executables will have the suffix .exe
EXESUFFIX = exe

# Names for building the client:
CLIENT_MAIN     = client
CLIENT_CXX      = client requests
CLIENT_COMMON   = crypto err file net
CLIENT_PROVIDED = # This build does not use any pre-compiled solution files

# Names for building the server
SERVER_MAIN     = server
SERVER_CXX      = server responses parsing my_storage
                  
SERVER_COMMON   = crypto err file net
SERVER_PROVIDED = sequentialmap_factories

# NB: This Makefile does not add extra CXXFLAGS

# Pull in the common build rules
include common.mk