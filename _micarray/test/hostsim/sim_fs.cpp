// Dateisystem-Nachbau: fs::File / fs::FS auf einem Ordner des PCs, FFat mit Kapazität und Fehlerfällen (siehe FFat.h)
#include "FS.h"
#include "FFat.h"
#include "sim.h"
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <mutex>
#include <vector>
#include <algorithm>
namespace sfs = std::filesystem;

static std::recursive_mutex fsMx;                    // wie FATFS: ein Volume, eine Sperre
static const size_t CLUSTER = 4096, OVERHEAD = 64 * 1024;

namespace fs {
class FSImpl {
 public:
  std::string root;
  bool mounted = false;
  mutable long long usedCache = -1;                   // belegter Platz, mitgezählt (sonst bei jedem Schreiben neu)
  std::string host(const char* p) const { return root + (p && p[0] == '/' ? "" : "/") + (p ? p : ""); }
  size_t capacity() const { return (size_t)sim_param("ffat_kb", 9216) * 1024; }
  size_t used() const {
    if (usedCache >= 0) return (size_t)usedCache;
    size_t u = OVERHEAD;
    std::error_code ec;
    for (auto& e : sfs::recursive_directory_iterator(root, ec))
      if (e.is_regular_file() && e.path().filename() != ".formatted") u += (e.file_size() + CLUSTER - 1) / CLUSTER * CLUSTER;
    usedCache = (long long)u;
    return u;
  }
};
struct File::Impl {
  FSImpl* fs = nullptr;
  std::string vpath, hpath, nameBuf;
  FILE* fp = nullptr;
  bool dir = false;
  std::vector<std::string> entries;
  size_t next = 0;
  ~Impl() { if (fp) fclose(fp); }
};

static size_t fileSize(FILE* fp) { long cur = ftell(fp); fseek(fp, 0, SEEK_END); long n = ftell(fp); fseek(fp, cur, SEEK_SET); return (size_t)n; }

size_t File::write(const uint8_t* b, size_t n) {
  std::lock_guard<std::recursive_mutex> l(fsMx);
  if (!p_ || !p_->fp) return 0;
  if (sim_fail("ffat_write_fail")) return 0;
  long slow = sim_param("ffat_slow", 0);
  if (slow > 0) sim_sleep_ms(slow);
  size_t pos = (size_t)ftell(p_->fp), size = fileSize(p_->fp);
  size_t alloc = (size + CLUSTER - 1) / CLUSTER * CLUSTER;
  size_t room = p_->fs->capacity() > p_->fs->used() ? p_->fs->capacity() - p_->fs->used() : 0;
  size_t maxEnd = alloc + room / CLUSTER * CLUSTER;            // weiter wächst die Datei nicht: Dateisystem voll
  size_t ok = pos >= maxEnd ? 0 : std::min(n, maxEnd - pos);
  size_t w = fwrite(b, 1, ok, p_->fp);
  size_t newSize = std::max(size, pos + w);
  if (p_->fs->usedCache >= 0) p_->fs->usedCache += (long long)((newSize + CLUSTER - 1) / CLUSTER * CLUSTER - alloc);
  return w;
}
size_t File::printf(const char* fmt, ...) {
  char buf[512]; va_list ap; va_start(ap, fmt); int n = vsnprintf(buf, sizeof(buf), fmt, ap); va_end(ap);
  return n > 0 ? write((const uint8_t*)buf, std::min((size_t)n, sizeof(buf) - 1)) : 0;
}
size_t File::read(uint8_t* b, size_t n) { std::lock_guard<std::recursive_mutex> l(fsMx); return p_ && p_->fp ? fread(b, 1, n, p_->fp) : 0; }
int File::available() { std::lock_guard<std::recursive_mutex> l(fsMx); if (!p_ || !p_->fp) return 0; return (int)(fileSize(p_->fp) - (size_t)ftell(p_->fp)); }
bool File::seek(uint32_t pos, SeekMode m) {
  std::lock_guard<std::recursive_mutex> l(fsMx);
  return p_ && p_->fp && fseek(p_->fp, (long)pos, m == SeekSet ? SEEK_SET : m == SeekCur ? SEEK_CUR : SEEK_END) == 0;
}
size_t File::position() { std::lock_guard<std::recursive_mutex> l(fsMx); return p_ && p_->fp ? (size_t)ftell(p_->fp) : 0; }
size_t File::size() { std::lock_guard<std::recursive_mutex> l(fsMx); return p_ && p_->fp ? fileSize(p_->fp) : 0; }
void File::flush() { std::lock_guard<std::recursive_mutex> l(fsMx); if (p_ && p_->fp) fflush(p_->fp); }
void File::close() { std::lock_guard<std::recursive_mutex> l(fsMx); if (p_ && p_->fp) { fclose(p_->fp); p_->fp = nullptr; } p_.reset(); }
File::operator bool() const { return p_ && (p_->fp || p_->dir); }
bool File::isDirectory() { return p_ && p_->dir; }
const char* File::name() { if (!p_) return ""; p_->nameBuf = sfs::path(p_->vpath).filename().string(); return p_->nameBuf.c_str(); }
const char* File::path() { return p_ ? p_->vpath.c_str() : ""; }
time_t File::getLastWrite() { return 0; }                     // ohne Uhrzeit (kein NTP im Simulator)
File File::openNextFile() {
  std::lock_guard<std::recursive_mutex> l(fsMx);
  if (!p_ || !p_->dir) return File();
  while (p_->next < p_->entries.size()) {
    std::string n = p_->entries[p_->next++];
    std::string v = p_->vpath + (p_->vpath.size() > 1 ? "/" : "") + n;
    File f = FS(p_->fs).open(v.c_str(), "r");
    if (f) return f;
  }
  return File();
}

File FS::open(const char* path, const char* mode, bool) {
  std::lock_guard<std::recursive_mutex> l(fsMx);
  if (!impl_ || !impl_->mounted || !path) return File();
  auto p = std::make_shared<File::Impl>();
  p->fs = impl_; p->vpath = path; p->hpath = impl_->host(path);
  std::error_code ec;
  if (sfs::is_directory(p->hpath, ec)) {
    p->dir = true;
    for (auto& e : sfs::directory_iterator(p->hpath, ec)) { auto n = e.path().filename().string(); if (n != ".formatted") p->entries.push_back(n); }
    std::sort(p->entries.begin(), p->entries.end());
    return File(p);
  }
  std::string m = mode ? mode : "r";
  const char* fm = m == "w" ? "wb" : m == "a" ? "ab" : m == "r+" ? "r+b" : m == "w+" ? "w+b" : "rb";
  if (m != "r" && m != "r+") impl_->usedCache = -1;   // neu/abgeschnitten: neu zählen
  p->fp = fopen(p->hpath.c_str(), fm);
  return p->fp ? File(p) : File();
}
bool FS::exists(const char* path) { std::lock_guard<std::recursive_mutex> l(fsMx); std::error_code ec; return impl_ && impl_->mounted && sfs::exists(impl_->host(path), ec); }
bool FS::remove(const char* path) {
  std::lock_guard<std::recursive_mutex> l(fsMx);
  std::error_code ec;
  if (impl_) impl_->usedCache = -1;
  return impl_ && impl_->mounted && sfs::is_regular_file(impl_->host(path), ec) && sfs::remove(impl_->host(path), ec);
}
bool FS::mkdir(const char* path) { std::lock_guard<std::recursive_mutex> l(fsMx); std::error_code ec; return impl_ && impl_->mounted && (sfs::create_directory(impl_->host(path), ec) || sfs::is_directory(impl_->host(path), ec)); }
bool FS::rmdir(const char* path) { std::lock_guard<std::recursive_mutex> l(fsMx); std::error_code ec; return impl_ && impl_->mounted && sfs::remove(impl_->host(path), ec); }
}  // namespace fs

// ---------------- FFat ----------------
static fs::FSImpl ffatImpl;
F_Fat FFat;
F_Fat::F_Fat() : fs::FS(&ffatImpl) {}

static std::string ffatRoot() {
  if (ffatImpl.root.empty()) {
    const char* r = getenv("SIM_FFAT");
    if (r && *r) ffatImpl.root = r;
    else { char t[] = "/tmp/simffatXXXXXX"; ffatImpl.root = mkdtemp(t) ? t : "/tmp"; }
    std::error_code ec; sfs::create_directories(ffatImpl.root, ec);
  }
  return ffatImpl.root;
}
bool F_Fat::begin(bool formatOnFail, const char*, uint8_t, const char*) {
  std::string root = ffatRoot();
  if (sim_fail("ffat_hang")) for (;;) sim_sleep_ms(100);
  if (sim_fail("ffat_fail")) return false;
  std::error_code ec;
  if (!sfs::exists(root + "/.formatted", ec)) {                 // noch nie formatiert: wie auf einem frischen ESP
    if (!formatOnFail || !format()) return false;
  }
  std::lock_guard<std::recursive_mutex> l(fsMx);
  ffatImpl.mounted = true;
  return true;
}
bool F_Fat::format(bool, char*) {
  std::string root = ffatRoot();
  if (sim_fail("ffat_fail")) return false;
  sim_sleep_ms(sim_param("ffat_format_ms", 2000));
  std::lock_guard<std::recursive_mutex> l(fsMx);
  std::error_code ec;
  for (auto& e : sfs::directory_iterator(root, ec)) sfs::remove_all(e.path(), ec);
  FILE* m = fopen((root + "/.formatted").c_str(), "w"); if (m) fclose(m);
  ffatImpl.usedCache = -1;
  return true;
}
size_t F_Fat::totalBytes() { return ffatImpl.mounted ? ffatImpl.capacity() : 0; }
size_t F_Fat::usedBytes() { std::lock_guard<std::recursive_mutex> l(fsMx); return ffatImpl.mounted ? ffatImpl.used() : 0; }
void F_Fat::end() { std::lock_guard<std::recursive_mutex> l(fsMx); ffatImpl.mounted = false; }
