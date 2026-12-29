/*
 * SPDX-License-Identifier: MIT
 */

#include "hdf5_file.h"

#include <algorithm>
#include <format>
#include <new>
#include <optional>
#include <shared_mutex>
#include <span>
#include <type_traits>
#include <utility>
#include <vector>

#include <hdf5.h>
#include <H5FDdevelop.h>

#include "fetched_bytes.h"
#include "file_change.h"
#include "file_turns.h"
#include "path_text.h"
#include "whole_file.h"

namespace bitoscope::hdf5 {

using display_text::pathText;

namespace {

using whole_file::FileChange;
using whole_file::WholeFile;

static_assert(std::is_same_v<FileId, hid_t>);

constexpr H5FD_class_value_t kDriverNumber = 511;

class FileContent {
 public:
  FileContent() = default;
  FileContent(const FileContent&) = delete;
  FileContent& operator=(const FileContent&) = delete;
  virtual ~FileContent() = default;
  virtual uint64_t size() const = 0;
  virtual bool read(H5FD_mem_t kind, uint64_t at, std::span<uint8_t> out) = 0;
  virtual void write(uint64_t at, std::span<const uint8_t> bytes) = 0;
  virtual void resize(uint64_t size) = 0;
};

class FetchedContent final : public FileContent {
 public:
  explicit FetchedContent(const FileChange& file) : bytes_(file.size()) {}
  uint64_t size() const override { return bytes_.size(); }
  bool read(H5FD_mem_t kind, uint64_t at, std::span<uint8_t> out) override {
    return kind == H5FD_MEM_DRAW && bytes_.changes().empty() ? bytes_.readSamples(at, out) : bytes_.read(at, out);
  }
  void write(uint64_t at, std::span<const uint8_t> bytes) override { bytes_.write(at, bytes); }
  void resize(uint64_t size) override { bytes_.resize(size); }

  FetchedBytes& bytes() { return bytes_; }
  std::expected<void, std::string> fetchLacking(const FileChange& file) {
    return bytes_.fetchLacking([&file](uint64_t at, std::span<uint8_t> out) { return file.read(at, out); });
  }

 private:
  FetchedBytes bytes_;
};

struct OpenFile : H5FD_t {
  std::shared_ptr<FileContent> content;
  haddr_t end = 0;
};

struct DriverInfo {
  const std::shared_ptr<FileContent>* content = nullptr;
};

OpenFile& fileOf(H5FD_t* file) { return *static_cast<OpenFile*>(file); }
const OpenFile& fileOf(const H5FD_t* file) { return *static_cast<const OpenFile*>(file); }

H5FD_t* openContent(const char*, unsigned, hid_t access, haddr_t) {
  const auto* info = static_cast<const DriverInfo*>(H5Pget_driver_info(access));
  if (info == nullptr) return nullptr;
  auto* file = new (std::nothrow) OpenFile{};
  if (file != nullptr) file->content = *info->content;
  return file;
}

herr_t closeContent(H5FD_t* file) {
  delete &fileOf(file);
  return 0;
}

herr_t tellFeatures(const H5FD_t*, unsigned long* flags) {
  if (flags != nullptr) {
    *flags = H5FD_FEAT_AGGREGATE_METADATA | H5FD_FEAT_ACCUMULATE_METADATA | H5FD_FEAT_DATA_SIEVE |
             H5FD_FEAT_AGGREGATE_SMALLDATA | H5FD_FEAT_DEFAULT_VFD_COMPATIBLE | H5FD_FEAT_READWRITE_NO_H5_CALLS;
  }
  return 0;
}

haddr_t endOfAddresses(const H5FD_t* file, H5FD_mem_t) { return fileOf(file).end; }

herr_t setEndOfAddresses(H5FD_t* file, H5FD_mem_t, haddr_t end) {
  fileOf(file).end = end;
  return 0;
}

haddr_t endOfContent(const H5FD_t* file, H5FD_mem_t) { return fileOf(file).content->size(); }

template <typename Call>
herr_t answered(Call call) noexcept {
  try {
    return call() ? 0 : -1;
  } catch (const std::bad_alloc&) {
    return -1;
  }
}

herr_t readContent(H5FD_t* file, H5FD_mem_t kind, hid_t, haddr_t at, size_t size, void* out) {
  return answered([&] { return fileOf(file).content->read(kind, at, {static_cast<uint8_t*>(out), size}); });
}

herr_t writeContent(H5FD_t* file, H5FD_mem_t, hid_t, haddr_t at, size_t size, const void* bytes) {
  return answered([&] {
    fileOf(file).content->write(at, {static_cast<const uint8_t*>(bytes), size});
    return true;
  });
}

herr_t cutContent(H5FD_t* file, hid_t, bool) {
  return answered([&] {
    fileOf(file).content->resize(fileOf(file).end);
    return true;
  });
}

H5FD_class_t driverClass() {
  H5FD_class_t driver{};
  driver.version = H5FD_CLASS_VERSION;
  driver.value = kDriverNumber;
  driver.name = "bitoscope_file";
  driver.maxaddr = HADDR_MAX;
  driver.fc_degree = H5F_CLOSE_STRONG;
  driver.fapl_size = sizeof(DriverInfo);
  driver.open = openContent;
  driver.close = closeContent;
  driver.query = tellFeatures;
  driver.get_eoa = endOfAddresses;
  driver.set_eoa = setEndOfAddresses;
  driver.get_eof = endOfContent;
  driver.read = readContent;
  driver.write = writeContent;
  driver.truncate = cutContent;
  constexpr H5FD_mem_t kFreeSpaceAsInDefaultDriver[] = H5FD_FLMAP_DICHOTOMY;
  std::ranges::copy(kFreeSpaceAsInDefaultDriver, driver.fl_map);
  return driver;
}

class AccessThrough {
 public:
  explicit AccessThrough(const std::shared_ptr<FileContent>& content) : properties_(H5Pcreate(H5P_FILE_ACCESS)) {
    static const H5FD_class_t kDriver = driverClass();
    static const hid_t driver = H5FDregister(&kDriver);
    const DriverInfo info{&content};
    H5Pset_driver(properties_, driver, &info);
    H5Eset_auto2(H5E_DEFAULT, nullptr, nullptr);
  }
  ~AccessThrough() { H5Pclose(properties_); }
  AccessThrough(const AccessThrough&) = delete;
  AccessThrough& operator=(const AccessThrough&) = delete;
  hid_t id() const { return properties_; }

 private:
  hid_t properties_;
};

class ClosedAtEnd {
 public:
  explicit ClosedAtEnd(hid_t file) : file_(file) {}
  ~ClosedAtEnd() { close(); }
  ClosedAtEnd(const ClosedAtEnd&) = delete;
  ClosedAtEnd& operator=(const ClosedAtEnd&) = delete;

  bool close() {
    const hid_t file = std::exchange(file_, H5I_INVALID_HID);
    return file < 0 || H5Fclose(file) >= 0;
  }

 private:
  hid_t file_;
};

std::unexpected<std::string> notReadable(const std::string& name) {
  return std::unexpected(std::format("HDF5: cannot open '{}': not readable HDF5 file", name));
}

std::unexpected<std::string> notClosed() { return std::unexpected(std::string("HDF5: cannot close file")); }

}

struct ReadFile::Opened {
  Opened(std::string shownName, std::shared_ptr<std::shared_mutex> turnsAtThis,
         std::shared_lock<std::shared_mutex> ownTurn, FileChange change)
      : name(std::move(shownName)),
        turns(std::move(turnsAtThis)),
        turn(std::move(ownTurn)),
        file(std::move(change)),
        content(std::make_shared<FetchedContent>(file)) {}

  std::string name;
  std::shared_ptr<std::shared_mutex> turns;
  std::shared_lock<std::shared_mutex> turn;
  FileChange file;
  std::shared_ptr<FetchedContent> content;
  FileId id = H5I_INVALID_HID;
};

ReadFile::ReadFile(std::unique_ptr<Opened> opened) : opened_(std::move(opened)) {}
ReadFile::ReadFile(ReadFile&&) noexcept = default;
ReadFile::~ReadFile() {
  if (!opened_) return;
  const std::lock_guard lock(libraryMutex());
  closeInHdf5();
}

std::expected<ReadFile, std::string> ReadFile::open(const std::filesystem::path& path) {
  std::string name = pathText(path);
  auto turns = turnsAtFile(path);
  std::shared_lock turn(*turns);
  auto change = FileChange::open(path, FileChange::Use::Read);
  if (!change) return std::unexpected(std::move(change.error()));
  ReadFile file(std::make_unique<Opened>(std::move(name), std::move(turns), std::move(turn), std::move(*change)));
  const auto isHdf5 = file.withHdf5([](FileId) { return std::expected<void, std::string>(); });
  if (!isHdf5) return std::unexpected(isHdf5.error());
  return file;
}

std::expected<FileId, std::string> ReadFile::openedInHdf5() const {
  if (opened_->id < 0) {
    opened_->id = H5Fopen(opened_->name.c_str(), H5F_ACC_RDONLY, AccessThrough(opened_->content).id());
  }
  if (opened_->id < 0) return notReadable(opened_->name);
  return opened_->id;
}

void ReadFile::closeInHdf5() const {
  const hid_t file = std::exchange(opened_->id, H5I_INVALID_HID);
  if (file >= 0) H5Fclose(file);
}

bool ReadFile::hadAllBytes() const {
  FetchedBytes& bytes = opened_->content->bytes();
  if (bytes.lacksAny()) return false;
  bytes.forgetSamples();
  return true;
}

std::expected<void, std::string> ReadFile::fetchLacking() const { return opened_->content->fetchLacking(opened_->file); }

uint64_t ReadFile::size() const { return opened_->file.size(); }

std::expected<void, std::string> ReadFile::readAt(uint64_t at, std::span<uint8_t> out) const {
  return opened_->file.read(at, out);
}

namespace {

std::expected<void, std::string> changeInMemory(const std::string& name, const std::shared_ptr<FetchedContent>& content,
                                                const std::function<std::expected<void, std::string>(FileId file)>& change) {
  const std::lock_guard lock(libraryMutex());
  const hid_t file = H5Fopen(name.c_str(), H5F_ACC_RDWR, AccessThrough(content).id());
  if (file < 0) return notReadable(name);
  ClosedAtEnd closing(file);
  if (auto changed = change(file); !changed) return changed;
  if (!closing.close()) return notClosed();
  return {};
}

std::unexpected<NotChanged> notChanged(std::string why, NotChanged::By by) {
  return std::unexpected(NotChanged{std::move(why), by});
}

std::expected<void, NotChanged> changeAndStore(FileChange& file, const std::string& name,
                                               const std::function<std::expected<void, std::string>(FileId file)>& change) {
  using By = NotChanged::By;
  const auto content = std::make_shared<FetchedContent>(file);
  FetchedBytes& bytes = content->bytes();
  for (;;) {
    auto changed = changeInMemory(name, content, change);
    if (!bytes.lacksAny()) {
      if (!changed) return notChanged(std::move(changed.error()), By::Change);
      break;
    }
    if (auto fetched = content->fetchLacking(file); !fetched) return notChanged(std::move(fetched.error()), By::Disk);
    bytes.forgetChanges();
  }
  for (const FetchedBytes::Piece& piece : bytes.changes()) {
    if (auto written = file.write(piece.at, piece.bytes); !written) return notChanged(std::move(written.error()), By::Disk);
  }
  file.resize(bytes.size());
  if (auto stored = file.store(); !stored) return notChanged(std::move(stored.error()), By::Disk);
  return {};
}

}

std::expected<void, NotChanged> changeFile(const std::filesystem::path& path,
                                           const std::function<std::expected<void, std::string>(FileId file)>& change) {
  const std::string name = pathText(path);
  const auto turns = turnsAtFile(path);
  const std::lock_guard turn(*turns);
  auto file = FileChange::open(path, FileChange::Use::Change);
  if (!file) return notChanged(std::move(file.error()), NotChanged::By::Disk);
  if (auto stored = changeAndStore(*file, name, change); !stored) return stored;
  if (!file->isStillNamed()) {
    return notChanged(std::format("{}: was replaced meanwhile", name), NotChanged::By::ReplacedMeanwhile);
  }
  return {};
}

class NewFile::Content final : public FileContent {
 public:
  explicit Content(WholeFile file) : file_(std::move(file)) {}
  uint64_t size() const override { return size_; }
  bool read(H5FD_mem_t, uint64_t at, std::span<uint8_t> out) override {
    return storeWritten().has_value() && file_.readAt(at, out).has_value();
  }
  void write(uint64_t at, std::span<const uint8_t> bytes) override {
    written_.push_back({at, std::vector<uint8_t>(bytes.begin(), bytes.end())});
    size_ = (std::max)(size_, at + bytes.size());
  }
  void resize(uint64_t size) override {
    written_.push_back({size, std::nullopt});
    size_ = size;
  }

  std::expected<void, std::string> storeWritten() {
    for (const Written& one : written_) {
      if (soFar_) soFar_ = one.bytes ? file_.writeAt(one.at, *one.bytes) : file_.resize(one.at);
    }
    written_.clear();
    return soFar_;
  }
  std::expected<void, std::string> bringToDisk() { return file_.bringToDisk(); }
  std::expected<void, whole_file::NotWritten> finish(whole_file::Existing existing) { return file_.finish(existing); }

 private:
  struct Written {
    uint64_t at = 0;
    std::optional<std::vector<uint8_t>> bytes;
  };

  WholeFile file_;
  uint64_t size_ = 0;
  std::vector<Written> written_;
  std::expected<void, std::string> soFar_;
};

std::expected<NewFile, std::string> NewFile::beside(const std::filesystem::path& target) {
  auto file = WholeFile::beside(target);
  if (!file) return std::unexpected(std::move(file.error()));
  auto content = std::make_shared<Content>(std::move(*file));
  const std::string name = pathText(target);
  const hid_t id = [&] {
    const std::lock_guard lock(libraryMutex());
    return H5Fcreate(name.c_str(), H5F_ACC_TRUNC, H5P_DEFAULT, AccessThrough(content).id());
  }();
  if (id < 0) return std::unexpected(std::format("HDF5: cannot create {}", name));
  return NewFile(target, std::move(content), id);
}

NewFile::NewFile(std::filesystem::path target, std::shared_ptr<Content> content, FileId id)
    : target_(std::move(target)), content_(std::move(content)), id_(id) {}
NewFile::NewFile(NewFile&& other) noexcept
    : target_(std::move(other.target_)),
      content_(std::move(other.content_)),
      id_(std::exchange(other.id_, H5I_INVALID_HID)) {}
NewFile::~NewFile() {
  if (id_ < 0) return;
  const std::lock_guard lock(libraryMutex());
  H5Fclose(id_);
}

std::expected<void, std::string> NewFile::storeWritten() const { return content_->storeWritten(); }

std::expected<void, std::string> NewFile::close() {
  return withHdf5([this](FileId) -> std::expected<void, std::string> {
    if (H5Fclose(std::exchange(id_, H5I_INVALID_HID)) < 0) return notClosed();
    return {};
  });
}

std::expected<void, whole_file::NotWritten> NewFile::finish(whole_file::Existing existing) {
  if (auto stored = content_->bringToDisk(); !stored) return stored;
  const auto turns = turnsAtFile(target_);
  const std::lock_guard turn(*turns);
  return content_->finish(existing);
}

}
