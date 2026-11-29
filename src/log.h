#ifndef LOG_H_INCLUDED
#define LOG_H_INCLUDED

#include <string>

void ypa_log_set_file(const std::string &path);
void ypa_log__ypa_general_log();
void ypa_log_out(const char *format, ...);

void init_d3dlog();
void log_d3dlog(const char *format, ...);

void init_dinputlog();

void LogStartupError(const char *);

void log_d3d_fail(const char *title, const char *msg, unsigned int errID);


void log_dinputlog(const char *format, ...);
void log_dinput_error(const char *title, const char *msg, unsigned int msgid);


#endif // LOG_H_INCLUDED
