#pragma once

#include <iostream>
#include <cstdlib>

#ifdef _WIN32
#include <intrin.h>
#define DEBUG_BREAK() __debugbreak()
#else
#define DEBUG_BREAK() __builtin_trap()
#endif

#include "ILogger.h"

#ifdef _DEBUG

#define ASSERT(expr)                                                   \
    do {                                                                   \
        if (!(expr)) {                                                     \
            std::cerr << "[ASSERT] " << #expr                              \
                      << " | FILE: " << __FILE__                           \
                      << " | LINE: " << __LINE__ << std::endl;             \
            DEBUG_BREAK();                                                 \
        }                                                                  \
    } while (0)

#define ASSERT_MSG(expr, msg)                                          \
    do {                                                                   \
        if (!(expr)) {                                                     \
            std::cerr << "[ASSERT] " << msg                                \
                      << " | EXPR: " << #expr                              \
                      << " | FILE: " << __FILE__                           \
                      << " | LINE: " << __LINE__ << std::endl;             \
            DEBUG_BREAK();                                                 \
        }                                                                  \
    } while (0)
#else

#define ASSERT(expr) ((void)0)
#define ASSERT_MSG(expr, msg) ((void)0)

#endif

#define SERVER_LOG_IMPL(logger, level, ...) \
    do {                                                                                    \
        try {                                                                               \
            auto _serverLogger = (logger);                                                  \
                                                                                            \
            if (_serverLogger && _serverLogger->IsEnabled(level)) {                         \
                _serverLogger->Logf(level, std::source_location::current(), __VA_ARGS__);   \
            }                                                                               \
        }                                                                                   \
        catch (...)                                                                         \
        {                                                                                   \
        }                                                                                   \
    } while (false)


#define SERVER_LOG_INFOF(logger, ...) \
    SERVER_LOG_IMPL(logger, LogLevel::Info, __VA_ARGS__)

#define SERVER_LOG_WARNF(logger, ...) \
    SERVER_LOG_IMPL(logger, LogLevel::Warn, __VA_ARGS__)

#define SERVER_LOG_ERRORF(logger, ...) \
    SERVER_LOG_IMPL(logger, LogLevel::Error, __VA_ARGS__)

#define SERVER_LOG_DEBUGF(logger, ...) \
    SERVER_LOG_IMPL(logger, LogLevel::Debug, __VA_ARGS__)

#define SERVER_LOG_TRACEF(logger, ...) \
    SERVER_LOG_IMPL(logger, LogLevel::Trace, __VA_ARGS__)

#define SERVER_LOG_FATALF(logger, ...) \
    SERVER_LOG_IMPL(logger, LogLevel::Fatal, __VA_ARGS__)
