#include <cstdlib>
#include <random>
#include <SDL3/SDL_timer.h>
#include "../fmtlib/printf.h"

#if defined(_WIN32)
#include <windows.h>
#else
#include <signal.h>
#include <spawn.h>
#include <sys/wait.h>
#include <unistd.h>
#include <climits>
#if defined(__APPLE__)
#include <mach-o/dyld.h>
#endif
extern char **environ;
#endif

#include "serverprocess.h"
#include "../log.h"

namespace Net
{

static std::string Program;
static std::vector<std::string> PassedOn;

void ServerProcess::SetProgram(const char *argv0, const std::vector<std::string> &passedOn)
{
#if defined(_WIN32)
    char path[MAX_PATH];
    DWORD got = GetModuleFileNameA(NULL, path, sizeof(path));
    Program = (got && got < sizeof(path)) ? std::string(path, got) : std::string(argv0 ? argv0 : "");
#else
    // The running program's own file, which a command found on PATH doesn't
    // name; resolved now, as the game may change its folder later
    char path[PATH_MAX];
    char resolved[PATH_MAX];
    std::string self;

#if defined(__APPLE__)
    uint32_t size = sizeof(path);

    if ( _NSGetExecutablePath(path, &size) == 0 )
        self = path;
#else
    ssize_t got = readlink("/proc/self/exe", path, sizeof(path) - 1);

    if ( got > 0 )
        self = std::string(path, got);
#endif

    if ( self.empty() && argv0 )
        self = argv0;

    Program = realpath(self.c_str(), resolved) ? std::string(resolved) : self;
#endif
    PassedOn = passedOn;
}

ServerProcess::~ServerProcess()
{
    Stop(0);
}

bool ServerProcess::Start(const std::string &level, uint16_t port)
{
    if ( Running() )
        Stop(0);

    if ( Program.empty() )
    {
        ypa_log_out("Hosting: no program to start the server with\n");
        return false;
    }

    std::random_device random;
    _key = fmt::sprintf("%08x%08x", random(), random());

    std::vector<std::string> args = {Program, "--host", level, "--headless",
                                     "--port", std::to_string(port), "--lobby", _key};

    args.insert(args.end(), PassedOn.begin(), PassedOn.end());

#if defined(_WIN32)
    std::string line;

    for ( const std::string &arg : args )
    {
        if ( !line.empty() )
            line += ' ';

        line += '"' + arg + '"';
    }

    STARTUPINFOA startup = {};
    startup.cb = sizeof(startup);
    PROCESS_INFORMATION info = {};

    if ( !CreateProcessA(NULL, &line[0], NULL, NULL, FALSE, CREATE_NO_WINDOW, NULL, NULL, &startup, &info) )
    {
        ypa_log_out("Hosting: can't start the server (%lu)\n", (unsigned long)GetLastError());
        return false;
    }

    CloseHandle(info.hThread);
    _process = info.hProcess;
#else
    std::vector<char *> argv;

    for ( std::string &arg : args )
        argv.push_back(&arg[0]);

    argv.push_back(NULL);

    pid_t pid = 0;
    int err = posix_spawn(&pid, Program.c_str(), NULL, NULL, argv.data(), environ);

    if ( err )
    {
        ypa_log_out("Hosting: can't start the server %s (%d)\n", Program.c_str(), err);
        return false;
    }

    _pid = pid;
#endif

    ypa_log_out("Hosting: started the server of level %s on port %d\n", level.c_str(), (int)port);
    return true;
}

bool ServerProcess::Running()
{
#if defined(_WIN32)
    if ( !_process )
        return false;

    DWORD code = 0;

    if ( GetExitCodeProcess((HANDLE)_process, &code) && code == STILL_ACTIVE )
        return true;

    ypa_log_out("Hosting: the server ended (%lu)\n", (unsigned long)code);
    CloseHandle((HANDLE)_process);
    _process = nullptr;
    return false;
#else
    if ( !_pid )
        return false;

    int status = 0;

    if ( waitpid(_pid, &status, WNOHANG) == 0 )
        return true;

    ypa_log_out("Hosting: the server ended (%d)\n", WIFEXITED(status) ? WEXITSTATUS(status) : -1);
    _pid = 0;
    return false;
#endif
}

void ServerProcess::Stop(uint32_t timeoutMs)
{
    uint64_t deadline = SDL_GetTicks() + timeoutMs;

    while ( Running() && SDL_GetTicks() < deadline )
        SDL_Delay(10);

    if ( !Running() )
        return;

    ypa_log_out("Hosting: ending the server\n");

#if defined(_WIN32)
    TerminateProcess((HANDLE)_process, 1);
    WaitForSingleObject((HANDLE)_process, 1000);
    CloseHandle((HANDLE)_process);
    _process = nullptr;
#else
    // SDL may take SIGTERM as a request to quit, which a server doesn't
    // read: then it's killed
    kill(_pid, SIGTERM);

    uint64_t killAt = SDL_GetTicks() + 1000;

    while ( waitpid(_pid, NULL, WNOHANG) == 0 )
    {
        if ( SDL_GetTicks() >= killAt )
        {
            kill(_pid, SIGKILL);
            waitpid(_pid, NULL, 0);
            break;
        }

        SDL_Delay(10);
    }

    _pid = 0;
#endif
}

}
