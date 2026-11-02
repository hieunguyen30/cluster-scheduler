#include "trace/gz_lines.h"

#include <zlib.h>

namespace kestrel::trace {

GzLineReader::GzLineReader(const std::string& path) {
  gzFile f = gzopen(path.c_str(), "rb");
  if (f != nullptr) gzbuffer(f, 1 << 18);
  file_ = f;
}

GzLineReader::~GzLineReader() {
  if (file_ != nullptr) gzclose(static_cast<gzFile>(file_));
}

bool GzLineReader::Next(std::string* line) {
  if (!ok()) return false;
  line->clear();
  char buf[4096];
  while (true) {
    char* got = gzgets(static_cast<gzFile>(file_), buf, sizeof buf);
    if (got == nullptr) {
      int err = 0;
      gzerror(static_cast<gzFile>(file_), &err);
      if (err != Z_OK && err != Z_STREAM_END) error_ = true;
      return !line->empty() && !error_;  // last line without a trailing newline
    }
    line->append(got);
    if (!line->empty() && line->back() == '\n') {
      line->pop_back();
      if (!line->empty() && line->back() == '\r') line->pop_back();
      return true;
    }
  }
}

void SplitCsv(std::string_view line, std::vector<std::string_view>* fields) {
  fields->clear();
  size_t start = 0;
  while (true) {
    size_t comma = line.find(',', start);
    if (comma == std::string_view::npos) {
      fields->push_back(line.substr(start));
      return;
    }
    fields->push_back(line.substr(start, comma - start));
    start = comma + 1;
  }
}

}  // namespace kestrel::trace
