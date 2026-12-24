#pragma once

#include <fcntl.h>

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <map>
#include <memory>
#include <string>

// The SD card as a map from path to content; an open file keeps its content alive.
class HalFile {
 public:
  explicit operator bool() const { return data != nullptr; }
  void close() { data.reset(); }
  bool isDirectory() const { return false; }
  size_t size() const { return data->size(); }
  bool seek(const size_t offset) {
    if (offset > data->size()) return false;
    pos = offset;
    return true;
  }
  bool truncate(const size_t length) {
    data->resize(length);
    return true;
  }
  int read(void* out, size_t count) {
    count = std::min(count, data->size() - pos);
    std::memcpy(out, data->data() + pos, count);
    pos += count;
    return static_cast<int>(count);
  }
  size_t write(const void* in, const size_t count) {
    if (append) pos = data->size();
    data->replace(pos, count, static_cast<const char*>(in), count);
    pos += count;
    return count;
  }
  size_t getName(char*, size_t) { return 0; }
  HalFile openNextFile() { return {}; }

  std::shared_ptr<std::string> data;
  size_t pos = 0;
  bool append = false;
};

class StorageStub {
 public:
  std::map<std::string, std::shared_ptr<std::string>> files;

  bool exists(const char* path) const { return files.count(path) != 0; }
  bool mkdir(const char*) { return true; }
  bool remove(const char* path) { return files.erase(path) != 0; }
  bool replaceFile(const char* from, const char* to) {
    if (!exists(from)) return false;
    files[to] = files[from];
    files.erase(from);
    return true;
  }
  HalFile open(const char* path, const int flags = O_RDONLY) {
    HalFile file;
    if (!exists(path) && (flags & O_CREAT)) files[path] = std::make_shared<std::string>();
    if (exists(path)) file.data = files[path];
    file.append = (flags & O_APPEND) != 0;
    return file;
  }
  bool openFileForRead(const char*, const std::string& path, HalFile& file) {
    file = open(path.c_str());
    return static_cast<bool>(file);
  }
  bool openFileForWrite(const char*, const std::string& path, HalFile& file) {
    files[path] = std::make_shared<std::string>();
    file = open(path.c_str());
    return true;
  }
};

inline StorageStub Storage;
