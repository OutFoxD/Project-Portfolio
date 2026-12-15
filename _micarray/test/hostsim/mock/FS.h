#pragma once
// Dateien wie auf dem ESP (fs::File, fs::FS) – im Simulator echte Dateien in einem Ordner auf dem PC (sim_fs.cpp)
#include <Arduino.h>
#include <memory>
#include <string>
#include <time.h>
enum SeekMode { SeekSet = 0, SeekCur = 1, SeekEnd = 2 };
#define FILE_READ "r"
#define FILE_WRITE "w"
#define FILE_APPEND "a"
namespace fs {
class FSImpl;
class File {
 public:
  struct Impl;
  File() {}
  explicit File(std::shared_ptr<Impl> p) : p_(p) {}
  size_t write(const uint8_t* b, size_t n);
  size_t write(uint8_t c) { return write(&c, 1); }
  size_t printf(const char* fmt, ...);
  size_t read(uint8_t* b, size_t n);
  int read() { uint8_t c; return read(&c, 1) == 1 ? c : -1; }
  int available();
  bool seek(uint32_t pos, SeekMode m = SeekSet);
  size_t position();
  size_t size();
  void flush();
  void close();
  explicit operator bool() const;
  bool isDirectory();
  const char* name();
  const char* path();
  time_t getLastWrite();
  File openNextFile();
 private:
  std::shared_ptr<Impl> p_;
};
class FS {
 public:
  explicit FS(FSImpl* impl) : impl_(impl) {}
  File open(const char* path, const char* mode = FILE_READ, bool create = false);
  File open(const String& path, const char* mode = FILE_READ, bool create = false) { return open(path.c_str(), mode, create); }
  bool exists(const char* path);
  bool exists(const String& path) { return exists(path.c_str()); }
  bool remove(const char* path);
  bool remove(const String& path) { return remove(path.c_str()); }
  bool mkdir(const char* path);
  bool mkdir(const String& path) { return mkdir(path.c_str()); }
  bool rmdir(const char* path);
 protected:
  FSImpl* impl_;
};
}  // namespace fs
using fs::File;
using fs::FS;
