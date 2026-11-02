// Streaming line reader for gzip-compressed text files (zlib), plus a comma splitter.
#pragma once

#include <string>
#include <string_view>
#include <vector>

namespace kestrel::trace {

class GzLineReader {
 public:
  explicit GzLineReader(const std::string& path);
  ~GzLineReader();
  GzLineReader(const GzLineReader&) = delete;
  GzLineReader& operator=(const GzLineReader&) = delete;

  bool ok() const { return file_ != nullptr && !error_; }
  // Next line without the trailing newline. Returns false at end of file or on error.
  bool Next(std::string* line);

 private:
  void* file_ = nullptr;  // gzFile
  bool error_ = false;
};

// Splits on commas. The trace format guarantees fields contain no commas, quotes or newlines.
void SplitCsv(std::string_view line, std::vector<std::string_view>* fields);

}  // namespace kestrel::trace
