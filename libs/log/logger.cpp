/*
 * SPDX-License-Identifier: MIT
 */

#include "logger.h"

namespace bitoscope::log {

void Logger::log(LogLevel level, std::string_view source, std::string_view message) {
  LogRecord record;
  record.timestamp = std::chrono::system_clock::now();
  record.level = level;
  record.source = std::string(source);
  record.message = std::string(message);
  ring_.push(std::move(record));
}

}
