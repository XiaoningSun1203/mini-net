# Configure + Generate
cmake -S . -B build

# Build
cmake --build build --target server client

# Run
./build/server
./build/client