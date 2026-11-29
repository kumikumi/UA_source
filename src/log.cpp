#include <stdio.h>
#include <stdarg.h>
#include "log.h"
#include "system/fsmgr.h"
#include "utils.h"

// A network game's server writes its own, as it runs in the same game
// folder as the game of its host
static std::string LogPath = "env/ypa_log.txt";

void ypa_log_set_file(const std::string &path)
{
    LogPath = path;
}

void ypa_log__ypa_general_log()
{
    FSMgr::FileHandle *f = FSMgr::iDir::openFileAlloc(LogPath, "w");
    if ( f )
    {
        f->printf("YPA General Log\n");
        f->printf("---------------\n");
        delete f;
    }
}

void ypa_log_out(const char *format, ...)
{
    va_list va;
    va_start(va, format);
    FSMgr::FileHandle *f = FSMgr::iDir::openFileAlloc(LogPath, "a");
    if ( f )
    {
        f->vprintf(format, va);
        delete f;
    }
    va_end(va);
}

void init_d3dlog()
{
    FSMgr::FileHandle *f = FSMgr::iDir::openFileAlloc("env/d3dlog.txt", "w");
    if ( f )
    {
        f->printf("YPA DD/D3D driver log\n---------------------\n");
        delete f;
    }
}

void log_d3dlog(const char *format, ...)
{
    va_list va;
    va_start(va, format);
    FSMgr::FileHandle *f = FSMgr::iDir::openFileAlloc("env/d3dlog.txt", "a");
    if ( f )
    {
        f->vprintf(format, va);
        delete f;
    }
    va_end(va);
}


void LogStartupError(const char *msg)
{
    ypa_log_out("LogStartupError: %s", msg);
}
