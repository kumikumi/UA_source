#ifndef LOG_H_INCLUDED
#define LOG_H_INCLUDED

#include <string>

void ypa_log_set_file(const std::string &path);
void ypa_log__ypa_general_log();
void ypa_log_out(const char *format, ...);

void init_d3dlog();
void log_d3dlog(const char *format, ...);

void LogStartupError(const char *);

#endif // LOG_H_INCLUDED
