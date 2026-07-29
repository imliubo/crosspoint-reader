#include "HalStorage.h"

#if CROSSPOINT_M5PAPERMONO

#include <FS.h>
#include <M5Unified.h>
#include <SD_MMC.h>

#include <algorithm>
#include <cassert>
#include <cstring>
#include <limits>

#include "Logging.h"

namespace {
constexpr uint8_t TF_POWER_PIN = 13;  // M5IOE1 GPIO14 uses zero-based index 13.

const char* modeForFlags(oflag_t flags) {
  if (flags & O_APPEND) return FILE_APPEND;
  if (flags & O_TRUNC) return FILE_WRITE;
  if (flags & (O_WRITE | O_RDWR)) return "r+";
  return FILE_READ;
}

bool createParentDirectories(const char* path) {
  String current;
  const char* slash = path;
  while ((slash = strchr(slash + 1, '/')) != nullptr) {
    current = String(path).substring(0, slash - path);
    if (!current.isEmpty() && !SD_MMC.exists(current) && !SD_MMC.mkdir(current)) return false;
  }
  return true;
}
}  // namespace

HalStorage HalStorage::instance;

HalStorage::HalStorage() {
  storageMutex = xSemaphoreCreateRecursiveMutex();
  assert(storageMutex != nullptr);
}

class HalStorage::StorageLock {
 public:
  StorageLock() { xSemaphoreTakeRecursive(HalStorage::getInstance().storageMutex, portMAX_DELAY); }
  ~StorageLock() { xSemaphoreGiveRecursive(HalStorage::getInstance().storageMutex); }
};

class HalFile::Impl {
 public:
  Impl(fs::File&& file, const char* path) : file(std::move(file)), path(path ? path : "") {}
  ~Impl() {
    HalStorage::StorageLock lock;
    file.close();
  }

  fs::File file;
  String path;
};

bool HalStorage::begin() {
  auto& ioe1 = M5.getIOExpander(0);
  ioe1.setHighImpedance(TF_POWER_PIN, false);
  ioe1.setDirection(TF_POWER_PIN, true);
  ioe1.digitalWrite(TF_POWER_PIN, true);
  delay(300);

  if (!SD_MMC.setPins(13, 12, 11, 10, 9, 8)) {
    LOG_ERR("SD", "Failed to configure PaperMono SDMMC pins");
    return false;
  }
  initialized = SD_MMC.begin("/sdcard", false, false, BOARD_MAX_SDMMC_FREQ, 8);
  LOG_INF("SD", "PaperMono SD card %s", initialized ? "ready" : "mount failed");
  return initialized;
}

bool HalStorage::ready() const { return initialized; }

std::vector<String> HalStorage::listFiles(const char* path, int maxFiles) {
  StorageLock lock;
  std::vector<String> result;
  fs::File dir = SD_MMC.open(path, FILE_READ);
  if (!dir || !dir.isDirectory()) return result;
  while (static_cast<int>(result.size()) < maxFiles) {
    fs::File entry = dir.openNextFile();
    if (!entry) break;
    if (!entry.isDirectory()) result.emplace_back(entry.name());
    entry.close();
  }
  dir.close();
  return result;
}

String HalStorage::readFile(const char* path) {
  StorageLock lock;
  fs::File file = SD_MMC.open(path, FILE_READ);
  if (!file) return "";
  String result;
  result.reserve(std::min<size_t>(file.size(), 50000));
  while (file.available() && result.length() < 50000) result += static_cast<char>(file.read());
  file.close();
  return result;
}

bool HalStorage::readFileToStream(const char* path, Print& out, size_t chunkSize) {
  StorageLock lock;
  fs::File file = SD_MMC.open(path, FILE_READ);
  if (!file) return false;
  uint8_t buffer[256];
  const size_t requested = chunkSize == 0 ? sizeof(buffer) : std::min(chunkSize, sizeof(buffer));
  while (file.available()) {
    const size_t count = file.read(buffer, requested);
    if (!count) break;
    out.write(buffer, count);
  }
  file.close();
  return true;
}

size_t HalStorage::readFileToBuffer(const char* path, char* buffer, size_t bufferSize, size_t maxBytes) {
  StorageLock lock;
  if (!buffer || bufferSize == 0) return 0;
  fs::File file = SD_MMC.open(path, FILE_READ);
  if (!file) {
    buffer[0] = '\0';
    return 0;
  }
  const size_t count = std::min(maxBytes == 0 ? bufferSize - 1 : maxBytes, bufferSize - 1);
  const size_t bytesRead = file.read(reinterpret_cast<uint8_t*>(buffer), count);
  buffer[bytesRead] = '\0';
  file.close();
  return bytesRead;
}

bool HalStorage::writeFile(const char* path, const String& content) {
  StorageLock lock;
  if (!createParentDirectories(path)) return false;
  fs::File file = SD_MMC.open(path, FILE_WRITE, true);
  if (!file) return false;
  const size_t written = file.write(reinterpret_cast<const uint8_t*>(content.c_str()), content.length());
  file.close();
  return written == content.length();
}

bool HalStorage::ensureDirectoryExists(const char* path) {
  StorageLock lock;
  if (SD_MMC.exists(path)) {
    fs::File file = SD_MMC.open(path);
    return file && file.isDirectory();
  }
  String child = String(path) + "/placeholder";
  return createParentDirectories(child.c_str()) && SD_MMC.exists(path);
}

HalFile::HalFile() = default;
HalFile::HalFile(std::unique_ptr<Impl> impl) : impl(std::move(impl)) {}
HalFile::~HalFile() = default;
HalFile::HalFile(HalFile&&) = default;
HalFile& HalFile::operator=(HalFile&&) = default;

HalFile HalStorage::open(const char* path, const oflag_t flags) {
  StorageLock lock;
  if ((flags & O_CREAT) && !createParentDirectories(path)) return {};
  fs::File file = SD_MMC.open(path, modeForFlags(flags), (flags & O_CREAT) != 0);
  return HalFile(std::make_unique<HalFile::Impl>(std::move(file), path));
}

bool HalStorage::mkdir(const char* path, const bool pFlag) {
  StorageLock lock;
  if (!pFlag) return SD_MMC.mkdir(path);
  String child = String(path) + "/placeholder";
  return createParentDirectories(child.c_str()) && SD_MMC.exists(path);
}
bool HalStorage::exists(const char* path) {
  StorageLock lock;
  return SD_MMC.exists(path);
}
bool HalStorage::remove(const char* path) {
  StorageLock lock;
  return SD_MMC.remove(path);
}
bool HalStorage::rename(const char* oldPath, const char* newPath) {
  StorageLock lock;
  return createParentDirectories(newPath) && SD_MMC.rename(oldPath, newPath);
}
bool HalStorage::rmdir(const char* path) {
  StorageLock lock;
  return SD_MMC.rmdir(path);
}

bool HalStorage::openFileForRead(const char* moduleName, const char* path, HalFile& file) {
  (void)moduleName;
  file = open(path, O_RDONLY);
  return static_cast<bool>(file);
}
bool HalStorage::openFileForRead(const char* moduleName, const std::string& path, HalFile& file) {
  return openFileForRead(moduleName, path.c_str(), file);
}
bool HalStorage::openFileForRead(const char* moduleName, const String& path, HalFile& file) {
  return openFileForRead(moduleName, path.c_str(), file);
}
bool HalStorage::openFileForWrite(const char* moduleName, const char* path, HalFile& file) {
  (void)moduleName;
  file = open(path, O_RDWR | O_CREAT | O_TRUNC);
  return static_cast<bool>(file);
}
bool HalStorage::openFileForWrite(const char* moduleName, const std::string& path, HalFile& file) {
  return openFileForWrite(moduleName, path.c_str(), file);
}
bool HalStorage::openFileForWrite(const char* moduleName, const String& path, HalFile& file) {
  return openFileForWrite(moduleName, path.c_str(), file);
}

bool HalStorage::removeDir(const char* path) {
  StorageLock lock;
  fs::File dir = SD_MMC.open(path);
  if (!dir || !dir.isDirectory()) return false;
  while (true) {
    fs::File entry = dir.openNextFile();
    if (!entry) break;
    const String entryPath = entry.path();
    const bool directory = entry.isDirectory();
    entry.close();
    if (directory ? !removeDir(entryPath.c_str()) : !SD_MMC.remove(entryPath)) return false;
  }
  dir.close();
  return SD_MMC.rmdir(path);
}

void HalFile::flush() {
  HalStorage::StorageLock lock;
  if (impl) impl->file.flush();
}
size_t HalFile::getName(char* name, size_t len) {
  HalStorage::StorageLock lock;
  if (!impl || !name || len == 0) return 0;
  const char* source = impl->file.name();
  const size_t sourceLen = strlen(source);
  strlcpy(name, source, len);
  return sourceLen;
}
size_t HalFile::size() { return impl ? impl->file.size() : 0; }
size_t HalFile::fileSize() { return size(); }
uint64_t HalFile::fileSize64() { return size(); }
bool HalFile::seek(size_t pos) { return seekSet(pos); }
bool HalFile::seek64(uint64_t pos) {
  return pos <= std::numeric_limits<uint32_t>::max() && seekSet(static_cast<size_t>(pos));
}
bool HalFile::seekCur(int64_t offset) {
  if (!impl) return false;
  const int64_t target = static_cast<int64_t>(impl->file.position()) + offset;
  return target >= 0 && target <= std::numeric_limits<uint32_t>::max() &&
         impl->file.seek(static_cast<uint32_t>(target), fs::SeekSet);
}
bool HalFile::seekSet(size_t offset) {
  HalStorage::StorageLock lock;
  return impl && offset <= std::numeric_limits<uint32_t>::max() && impl->file.seek(offset, fs::SeekSet);
}
int HalFile::available() const { return impl ? impl->file.available() : 0; }
size_t HalFile::position() const { return impl ? impl->file.position() : 0; }
int HalFile::read(void* buf, size_t count) {
  HalStorage::StorageLock lock;
  return impl ? static_cast<int>(impl->file.read(static_cast<uint8_t*>(buf), count)) : -1;
}
int HalFile::read() {
  HalStorage::StorageLock lock;
  return impl ? impl->file.read() : -1;
}
size_t HalFile::write(const void* buf, size_t count) {
  HalStorage::StorageLock lock;
  return impl ? impl->file.write(static_cast<const uint8_t*>(buf), count) : 0;
}
size_t HalFile::write(uint8_t b) { return write(&b, 1); }
bool HalFile::rename(const char* newPath) {
  HalStorage::StorageLock lock;
  if (!impl || !createParentDirectories(newPath) || !SD_MMC.rename(impl->path, newPath)) return false;
  impl->path = newPath;
  return true;
}
bool HalFile::isDirectory() const { return impl && impl->file.isDirectory(); }
void HalFile::rewindDirectory() {
  HalStorage::StorageLock lock;
  if (impl) impl->file.rewindDirectory();
}
bool HalFile::close() {
  HalStorage::StorageLock lock;
  if (!impl) return false;
  impl->file.close();
  return true;
}
HalFile HalFile::openNextFile() {
  HalStorage::StorageLock lock;
  if (!impl) return {};
  fs::File next = impl->file.openNextFile();
  const char* path = next ? next.path() : "";
  return HalFile(std::make_unique<Impl>(std::move(next), path));
}
bool HalFile::isOpen() const { return impl && static_cast<bool>(impl->file); }
HalFile::operator bool() const { return isOpen(); }

#endif
