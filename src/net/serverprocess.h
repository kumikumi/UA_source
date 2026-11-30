#ifndef NET_SERVERPROCESS_H_INCLUDED
#define NET_SERVERPROCESS_H_INCLUDED

#include <cstdint>
#include <string>
#include <vector>

namespace Net
{

// The server of a game this machine hosts from a window (--host, or hosting
// from the menus): the game itself, started again --headless in the lobby
// (--lobby), which the window then joins as a client like everyone else. It
// ends when its leader, the one with the key, leaves.
class ServerProcess
{
public:
    // The program and what of its command line a server it starts takes
    // over (-env, --mod, --devmode): once, at the start
    static void SetProgram(const char *argv0, const std::vector<std::string> &passedOn);

    ~ServerProcess();

    // Starts the server of the level, by its identifier, on the port, with a
    // key of its own, which Key() then gives. False, after logging why, when
    // it can't.
    bool Start(const std::string &level, uint16_t port);

    const std::string &Key() const { return _key; }

    // Whether it still runs: once it's ended by itself, the reason in the
    // log (its exit code)
    bool Running();

    // Waits up to timeoutMs for it to end, as it does once its leader has
    // left, then ends it
    void Stop(uint32_t timeoutMs);

protected:
    std::string _key;
#if defined(_WIN32)
    void *_process = nullptr;
#else
    int _pid = 0;
#endif
};

}

#endif
