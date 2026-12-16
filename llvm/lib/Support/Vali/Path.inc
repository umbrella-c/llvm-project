//===- Vali/Path.inc - Vali Path Implementation ----------------*- C++ -*-===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//
//
// This file implements the Vali specific implementation of the Path API.
//
//===----------------------------------------------------------------------===//

#include "llvm/ADT/STLExtras.h"
#include "llvm/Support/Errc.h"
#include "llvm/Support/ErrorHandling.h"
#include "llvm/Support/Process.h"
#include <os/mollenos.h>
#include <os/services/file.h>
#include <os/services/path.h>
#include <os/services/process.h>
#include <errno.h>
#include <io.h>
#include <stdio.h>
#include <sys/mman.h>
extern "C" {
#include <sys/stat.h>
}

using namespace llvm;

namespace llvm {
namespace sys {
namespace fs {

const file_t kInvalidFile = -1;

std::string getMainExecutableImpl(const char *argv0, void *MainAddr) {
  return std::string(argv0 ? argv0 : "");
}

std::string getMainExecutable(const char *argv0, void *MainAddr) {
  return getMainExecutableImpl(argv0, MainAddr);
}

UniqueID file_status::getUniqueID() const {
  uint64_t FileID = (uint64_t(FileIndexHigh) << 32) | FileIndexLow;
  return UniqueID(VolumeSerialNumber, FileID);
}

TimePoint<> basic_file_status::getLastAccessedTime() const {
  uint64_t Time = (uint64_t(LastAccessedTimeHigh) << 32) | LastAccessedTimeLow;
  return toTimePoint(Time);
}

TimePoint<> basic_file_status::getLastModificationTime() const {
  uint64_t Time = (uint64_t(LastWriteTimeHigh) << 32) | LastWriteTimeLow;
  return toTimePoint(Time);
}

uint32_t file_status::getLinkCount() const { return NumLinks; }

file_t getStdinHandle() { return STDIN_FILENO; }
file_t getStdoutHandle() { return STDOUT_FILENO; }
file_t getStderrHandle() { return STDERR_FILENO; }

ErrorOr<space_info> disk_space(const Twine &Path) {
  SmallString<256> PathStorage;
  StringRef P = Path.toNullTerminatedStringRef(PathStorage);

  OSFileSystemDescriptor_t Descriptor;
  if (::GetFileSystemInformationFromPath(P.begin(), 1, &Descriptor) != OS_EOK)
    return make_error_code(errc::no_such_file_or_directory);

  uint64_t SegmentSize = Descriptor.BlockSize * Descriptor.BlocksPerSegment;
  space_info SpaceInfo;
  SpaceInfo.capacity = Descriptor.SegmentsTotal.QuadPart * SegmentSize;
  SpaceInfo.free = Descriptor.SegmentsFree.QuadPart * SegmentSize;
  SpaceInfo.available = SpaceInfo.free;
  return SpaceInfo;
}

std::error_code current_path(SmallVectorImpl<char> &Result) {
  Result.clear();
  Result.resize_for_overwrite(_MAXPATH);
  if (::OSProcessWorkingDirectory(UUID_INVALID, Result.data(), Result.size()) !=
      OS_EOK)
    return make_error_code(errc::io_error);
  Result.truncate(strlen(Result.data()));
  return std::error_code();
}

std::error_code set_current_path(const Twine &Path) {
  SmallString<256> PathStorage;
  StringRef P = Path.toNullTerminatedStringRef(PathStorage);
  if (::OSProcessSetWorkingDirectory(P.begin()) != OS_EOK)
    return make_error_code(errc::no_such_file_or_directory);
  return std::error_code();
}

std::error_code create_directory(const Twine &Path, bool IgnoreExisting,
                                 perms Perms) {
  SmallString<256> PathStorage;
  StringRef P = Path.toNullTerminatedStringRef(PathStorage);

  if (::mkdir(P.begin(), static_cast<unsigned>(Perms)) == -1) {
    if (errno != EEXIST || !IgnoreExisting)
      return std::error_code(errno, std::generic_category());
  }
  return std::error_code();
}

std::error_code create_link(const Twine &To, const Twine &From) {
  SmallString<256> FromStorage;
  SmallString<256> ToStorage;
  StringRef F = From.toNullTerminatedStringRef(FromStorage);
  StringRef T = To.toNullTerminatedStringRef(ToStorage);
  if (::link(F.begin(), T.begin(), 1) != 0)
    return std::error_code(errno, std::generic_category());
  return std::error_code();
}

std::error_code create_hard_link(const Twine &To, const Twine &From) {
  SmallString<256> FromStorage;
  SmallString<256> ToStorage;
  StringRef F = From.toNullTerminatedStringRef(FromStorage);
  StringRef T = To.toNullTerminatedStringRef(ToStorage);
  if (::link(F.begin(), T.begin(), 0) != 0)
    return std::error_code(errno, std::generic_category());
  return std::error_code();
}

std::error_code remove(const Twine &Path, bool IgnoreNonExisting) {
  SmallString<256> PathStorage;
  StringRef P = Path.toNullTerminatedStringRef(PathStorage);

  if (::remove(P.begin()) == 0)
    return std::error_code();
  if (IgnoreNonExisting && errno == ENOENT)
    return std::error_code();
  return std::error_code(errno, std::generic_category());
}

std::error_code is_local(const Twine &Path, bool &Result) {
  SmallString<256> PathStorage;
  StringRef P = Path.toNullTerminatedStringRef(PathStorage);

  OSStorageDescriptor_t Descriptor;
  if (::GetStorageInformationFromPath(P.begin(), 1, &Descriptor) != OS_EOK)
    return make_error_code(errc::no_such_file_or_directory);

  Result = (Descriptor.Flags & STORAGE_STATIC) != 0;
  return std::error_code();
}

std::error_code is_local(int FD, bool &Result) {
  OSStorageDescriptor_t Descriptor;
  if (::GetStorageInformationFromFd(FD, &Descriptor) != OS_EOK)
    return make_error_code(errc::no_such_file_or_directory);

  Result = (Descriptor.Flags & STORAGE_STATIC) != 0;
  return std::error_code();
}

std::error_code rename(const Twine &From, const Twine &To) {
  SmallString<256> FromStorage;
  SmallString<256> ToStorage;
  StringRef F = From.toNullTerminatedStringRef(FromStorage);
  StringRef T = To.toNullTerminatedStringRef(ToStorage);
  if (::rename(F.begin(), T.begin()) == -1)
    return std::error_code(errno, std::generic_category());
  return std::error_code();
}

std::error_code resize_file(int FD, uint64_t Size) {
  if (::SetFileSizeFromFd(FD, static_cast<size_t>(Size)) != OS_EOK)
    return std::error_code(errno, std::generic_category());
  return std::error_code();
}

std::error_code access(const Twine &Path, AccessMode Mode) {
  SmallString<256> PathStorage;
  StringRef P = Path.toNullTerminatedStringRef(PathStorage);

  OSFileDescriptor_t Descriptor;
  if (::GetFileInformationFromPath(P.begin(), 1, &Descriptor) != OS_EOK)
    return make_error_code(errc::no_such_file_or_directory);

  if (Mode == AccessMode::Write &&
      !(Descriptor.Permissions & FILE_PERMISSION_WRITE))
    return make_error_code(errc::permission_denied);
  if (Mode == AccessMode::Execute &&
      !(Descriptor.Permissions & FILE_PERMISSION_EXECUTE))
    return make_error_code(errc::permission_denied);
  return std::error_code();
}

bool can_execute(const Twine &Path) {
  return !access(Path, AccessMode::Execute) ||
         !access(Twine(Path.str() + ".run"), AccessMode::Execute);
}

bool equivalent(file_status A, file_status B) {
  assert(status_known(A) && status_known(B));
  return A.FileSizeHigh == B.FileSizeHigh &&
         A.FileSizeLow == B.FileSizeLow &&
         A.LastAccessedTimeHigh == B.LastAccessedTimeHigh &&
         A.LastAccessedTimeLow == B.LastAccessedTimeLow &&
         A.LastWriteTimeHigh == B.LastWriteTimeHigh &&
         A.LastWriteTimeLow == B.LastWriteTimeLow &&
         A.VolumeSerialNumber == B.VolumeSerialNumber &&
         A.FileIndexHigh == B.FileIndexHigh &&
         A.FileIndexLow == B.FileIndexLow;
}

std::error_code equivalent(const Twine &A, const Twine &B, bool &Result) {
  file_status FSA, FSB;
  if (std::error_code EC = status(A, FSA))
    return EC;
  if (std::error_code EC = status(B, FSB))
    return EC;
  Result = equivalent(FSA, FSB);
  return std::error_code();
}

static file_type file_type_from_flags(unsigned Flags) {
  switch (Flags & FILE_FLAG_TYPE(Flags)) {
  case FILE_FLAG_DIRECTORY:
    return file_type::directory_file;
  case FILE_FLAG_LINK:
    return file_type::symlink_file;
  case FILE_FLAG_FILE:
    return file_type::regular_file;
  default:
    return file_type::type_unknown;
  }
}

static perms perms_from_flags(unsigned Permissions) {
  unsigned Result = 0;
  if (Permissions & FILE_PERMISSION_OWNER_READ)
    Result |= owner_read;
  if (Permissions & FILE_PERMISSION_OWNER_WRITE)
    Result |= owner_write;
  if (Permissions & FILE_PERMISSION_OWNER_EXECUTE)
    Result |= owner_exe;
  if (Permissions & FILE_PERMISSION_GROUP_READ)
    Result |= group_read;
  if (Permissions & FILE_PERMISSION_GROUP_WRITE)
    Result |= group_write;
  if (Permissions & FILE_PERMISSION_GROUP_EXECUTE)
    Result |= group_exe;
  if (Permissions & FILE_PERMISSION_OTHER_READ)
    Result |= others_read;
  if (Permissions & FILE_PERMISSION_OTHER_WRITE)
    Result |= others_write;
  if (Permissions & FILE_PERMISSION_OTHER_EXECUTE)
    Result |= others_exe;
  return static_cast<perms>(Result);
}

static unsigned flags_from_perms(perms Perms) {
  unsigned Result = 0;
  if (Perms & owner_read)
    Result |= FILE_PERMISSION_OWNER_READ;
  if (Perms & owner_write)
    Result |= FILE_PERMISSION_OWNER_WRITE;
  if (Perms & owner_exe)
    Result |= FILE_PERMISSION_OWNER_EXECUTE;
  if (Perms & group_read)
    Result |= FILE_PERMISSION_GROUP_READ;
  if (Perms & group_write)
    Result |= FILE_PERMISSION_GROUP_WRITE;
  if (Perms & group_exe)
    Result |= FILE_PERMISSION_GROUP_EXECUTE;
  if (Perms & others_read)
    Result |= FILE_PERMISSION_OTHER_READ;
  if (Perms & others_write)
    Result |= FILE_PERMISSION_OTHER_WRITE;
  if (Perms & others_exe)
    Result |= FILE_PERMISSION_OTHER_EXECUTE;
  return Result;
}

static void fillFileStatus(const OSFileDescriptor_t &Descriptor,
                           file_status &Result) {
  uint64_t Accessed = Descriptor.AccessedAt.Seconds;
  uint64_t Modified = Descriptor.ModifiedAt.Seconds;
  uint64_t FileID = Descriptor.Id;

  Result = file_status(file_type_from_flags(Descriptor.Flags),
                       perms_from_flags(Descriptor.Permissions), 1,
                       static_cast<uint32_t>(Accessed >> 32),
                       static_cast<uint32_t>(Accessed),
                       static_cast<uint32_t>(Modified >> 32),
                       static_cast<uint32_t>(Modified),
                       static_cast<uint32_t>(Descriptor.StorageId),
                       Descriptor.Size.u.HighPart, Descriptor.Size.u.LowPart,
                       static_cast<uint32_t>(FileID >> 32),
                       static_cast<uint32_t>(FileID));
}

std::error_code status(const Twine &Path, file_status &Result, bool Follow) {
  SmallString<256> PathStorage;
  StringRef P = Path.toNullTerminatedStringRef(PathStorage);

  OSFileDescriptor_t Descriptor;
  if (::GetFileInformationFromPath(P.begin(), static_cast<int>(Follow),
                                   &Descriptor) != OS_EOK) {
    Result = file_status(file_type::file_not_found);
    return make_error_code(errc::no_such_file_or_directory);
  }

  fillFileStatus(Descriptor, Result);
  return std::error_code();
}

std::error_code status(int FD, file_status &Result) {
  OSFileDescriptor_t Descriptor;
  if (::GetFileInformationFromFd(FD, &Descriptor) != OS_EOK) {
    Result = file_status(file_type::file_not_found);
    return make_error_code(errc::no_such_file_or_directory);
  }

  fillFileStatus(Descriptor, Result);
  return std::error_code();
}

unsigned getUmask() { return 0; }

std::error_code setPermissions(const Twine &Path, perms Permissions) {
  SmallString<256> PathStorage;
  StringRef P = Path.toNullTerminatedStringRef(PathStorage);

  if (::ChangeFilePermissionsFromPath(P.begin(), flags_from_perms(Permissions)) !=
      OS_EOK)
    return std::error_code(errno, std::generic_category());
  return std::error_code();
}

std::error_code setPermissions(int FD, perms Permissions) {
  if (::ChangeFilePermissionsFromFd(FD, flags_from_perms(Permissions)) != OS_EOK)
    return std::error_code(errno, std::generic_category());
  return std::error_code();
}

std::error_code setLastAccessAndModificationTime(int FD, TimePoint<> AccessTime,
                                                 TimePoint<> ModificationTime) {
  return make_error_code(errc::function_not_supported);
}

std::error_code mapped_file_region::init(int FD, uint64_t Offset, mapmode Mode,
                                         const char *Name) {
  assert(Size != 0);

  int Flags = (Mode == readwrite) ? MAP_SHARED : MAP_PRIVATE;
  int Prot = (Mode == readonly) ? PROT_READ : (PROT_READ | PROT_WRITE);
#if defined(MAP_NORESERVE)
  Flags |= MAP_NORESERVE;
#endif
  Mapping = ::mmap(nullptr, Size, Prot, Flags, FD, static_cast<off_t>(Offset));
  if (Mapping == (void *)-1) {
    Mapping = nullptr;
    return std::error_code(errno, std::generic_category());
  }
  return std::error_code();
}

mapped_file_region::mapped_file_region(int FD, mapmode Mode, size_t Length,
                                       uint64_t Offset, std::error_code &EC,
                                       const char *Name)
    : Size(Length), Mode(Mode) {
  EC = init(FD, Offset, Mode, Name);
  if (EC)
    copyFrom(mapped_file_region());
}

void mapped_file_region::unmapImpl() {
  if (Mapping)
    ::munmap(Mapping, Size);
}

std::error_code mapped_file_region::sync() const {
  if (::msync(Mapping, Size, MS_SYNC) != 0)
    return std::error_code(errno, std::generic_category());
  return std::error_code();
}

void mapped_file_region::dontNeedImpl() {}

void mapped_file_region::willNeedImpl() {}

void mapped_file_region::randomAccessImpl() {}

int mapped_file_region::alignment() {
  return static_cast<int>(Process::getPageSizeEstimate());
}

std::error_code detail::directory_iterator_construct(detail::DirIterState &It,
                                                     StringRef Path,
                                                     bool FollowSymlinks) {
  SmallString<256> PathStorage(Path);
  DIR *Directory = ::opendir(PathStorage.c_str());
  if (!Directory)
    return std::error_code(errno, std::generic_category());

  It.IterationHandle = reinterpret_cast<intptr_t>(Directory);
  // Add something for replace_filename to replace.
  path::append(PathStorage, ".");
  It.CurrentEntry = directory_entry(PathStorage.str(), FollowSymlinks);
  return directory_iterator_increment(It);
}

std::error_code detail::directory_iterator_destruct(detail::DirIterState &It) {
  if (It.IterationHandle)
    ::closedir(reinterpret_cast<DIR *>(It.IterationHandle));
  It.IterationHandle = 0;
  It.CurrentEntry = directory_entry();
  return std::error_code();
}

static file_type direntType(dirent *Entry) {
  switch (Entry->d_type) {
  case DT_BLK:
    return file_type::block_file;
  case DT_CHR:
    return file_type::character_file;
  case DT_DIR:
    return file_type::directory_file;
  case DT_FIFO:
    return file_type::fifo_file;
  case DT_LNK:
    return file_type::symlink_file;
  case DT_REG:
    return file_type::regular_file;
  case DT_SOCK:
    return file_type::socket_file;
  case DT_UNKNOWN:
    break;
  }
  return file_type::type_unknown;
}

std::error_code detail::directory_iterator_increment(detail::DirIterState &It) {
  errno = 0;
  dirent *CurDir = ::readdir(reinterpret_cast<DIR *>(It.IterationHandle));
  if (CurDir == nullptr && errno != 0)
    return std::error_code(errno, std::generic_category());
  if (CurDir != nullptr) {
    StringRef Name(CurDir->d_name);
    if ((Name.size() == 1 && Name[0] == '.') ||
        (Name.size() == 2 && Name[0] == '.' && Name[1] == '.'))
      return directory_iterator_increment(It);
    It.CurrentEntry.replace_filename(Name, direntType(CurDir));
  } else {
    return directory_iterator_destruct(It);
  }
  return std::error_code();
}

ErrorOr<basic_file_status> directory_entry::status() const {
  file_status S;
  if (auto EC = fs::status(Path, S, FollowSymlinks))
    return EC;
  return S;
}

static int nativeOpenFlags(CreationDisposition Disp, OpenFlags Flags,
                           FileAccess Access) {
  int Result = 0;
  if (Access == FA_Read)
    Result |= O_RDONLY;
  else if (Access == FA_Write)
    Result |= O_WRONLY;
  else if (Access == (FA_Read | FA_Write))
    Result |= O_RDWR;

  if (Flags & OF_Append)
    Disp = CD_OpenAlways;

  if (Disp == CD_CreateNew) {
    Result |= O_CREAT | O_EXCL;
  } else if (Disp == CD_CreateAlways) {
    Result |= O_CREAT | O_TRUNC;
  } else if (Disp == CD_OpenAlways) {
    Result |= O_CREAT;
  }

  if (Flags & OF_Append)
    Result |= O_APPEND;

  return Result;
}

std::error_code openFile(const Twine &Name, int &ResultFD,
                         CreationDisposition Disp, FileAccess Access,
                         OpenFlags Flags, unsigned Mode) {
  int OpenFlags = nativeOpenFlags(Disp, Flags, Access);

  SmallString<256> Storage;
  StringRef P = Name.toNullTerminatedStringRef(Storage);
  ResultFD = ::open(P.begin(), OpenFlags, Mode);
  if (ResultFD < 0)
    return std::error_code(errno, std::generic_category());
  return std::error_code();
}

Expected<int> openNativeFile(const Twine &Name, CreationDisposition Disp,
                             FileAccess Access, OpenFlags Flags,
                             unsigned Mode) {
  int FD;
  std::error_code EC = openFile(Name, FD, Disp, Access, Flags, Mode);
  if (EC)
    return errorCodeToError(EC);
  return FD;
}

Expected<file_t> openNativeFileForRead(const Twine &Name, OpenFlags Flags,
                                       SmallVectorImpl<char> *RealPath) {
  file_t ResultFD;
  std::error_code EC = openFileForRead(Name, ResultFD, Flags, RealPath);
  if (EC)
    return errorCodeToError(EC);
  return ResultFD;
}

Expected<size_t> readNativeFile(file_t FD, MutableArrayRef<char> Buf) {
  ssize_t NumRead = ::read(FD, Buf.data(), Buf.size());
  if (NumRead == -1)
    return errorCodeToError(std::error_code(errno, std::generic_category()));
  return static_cast<size_t>(NumRead);
}

Expected<size_t> readNativeFileSlice(file_t FD, MutableArrayRef<char> Buf,
                                     uint64_t Offset) {
  if (::lseeki64(FD, static_cast<long long>(Offset), SEEK_SET) == -1)
    return errorCodeToError(std::error_code(errno, std::generic_category()));
  return readNativeFile(FD, Buf);
}

std::error_code tryLockFile(int FD, std::chrono::milliseconds Timeout,
                            LockKind Kind) {
  return std::error_code();
}

std::error_code lockFile(int FD, LockKind Kind) { return std::error_code(); }

std::error_code unlockFile(int FD) { return std::error_code(); }

std::error_code closeFile(file_t &F) {
  file_t TmpF = F;
  F = kInvalidFile;
  return Process::SafelyCloseFileDescriptor(TmpF);
}

std::error_code openFileForRead(const Twine &Name, int &ResultFD,
                                OpenFlags Flags,
                                SmallVectorImpl<char> *RealPath) {
  std::error_code EC =
      openFile(Name, ResultFD, CD_OpenExisting, FA_Read, Flags, 0666);
  if (EC)
    return EC;

  if (!RealPath)
    return std::error_code();
  RealPath->clear();

  SmallString<256> Storage;
  StringRef P = Name.toNullTerminatedStringRef(Storage);
  char Buffer[_MAXPATH];
  if (::OSGetFullPath(P.begin(), 1, Buffer, sizeof(Buffer)) == OS_EOK)
    RealPath->append(Buffer, Buffer + strlen(Buffer));
  return std::error_code();
}

template <typename T>
static std::error_code remove_directories_impl(const T &Entry,
                                               bool IgnoreErrors) {
  std::error_code EC;
  directory_iterator Begin(Entry, EC, false);
  directory_iterator End;
  while (Begin != End) {
    auto &Item = *Begin;
    ErrorOr<basic_file_status> St = Item.status();
    if (St) {
      if (is_directory(*St)) {
        EC = remove_directories_impl(Item, IgnoreErrors);
        if (EC && !IgnoreErrors)
          return EC;
      }

      EC = fs::remove(Item.path(), true);
      if (EC && !IgnoreErrors)
        return EC;
    } else if (!IgnoreErrors) {
      return St.getError();
    }

    Begin.increment(EC);
    if (EC && !IgnoreErrors)
      return EC;
  }
  return std::error_code();
}

std::error_code remove_directories(const Twine &Path, bool IgnoreErrors) {
  auto EC = remove_directories_impl(Path, IgnoreErrors);
  if (EC && !IgnoreErrors)
    return EC;
  EC = fs::remove(Path, true);
  if (EC && !IgnoreErrors)
    return EC;
  return std::error_code();
}

static void expandTildeExpr(SmallVectorImpl<char> &Path) {
  if (Path.empty() || Path[0] != '~')
    return;

  StringRef PathStr(Path.begin(), Path.size());
  PathStr = PathStr.drop_front();
  StringRef Expr =
      PathStr.take_until([](char C) { return path::is_separator(C); });

  if (!Expr.empty())
    return;

  SmallString<256> HomeDir;
  if (!path::home_directory(HomeDir))
    return;

  Path[0] = HomeDir[0];
  Path.insert(Path.begin() + 1, HomeDir.begin() + 1, HomeDir.end());
}

void expand_tilde(const Twine &Path, SmallVectorImpl<char> &Dest) {
  Dest.clear();
  if (Path.isTriviallyEmpty())
    return;

  Path.toVector(Dest);
  expandTildeExpr(Dest);
}

std::error_code real_path(const Twine &Path, SmallVectorImpl<char> &Dest,
                          bool ExpandTilde) {
  Dest.clear();
  if (Path.isTriviallyEmpty())
    return std::error_code();

  if (ExpandTilde) {
    SmallString<256> Storage;
    Path.toVector(Storage);
    expandTildeExpr(Storage);
    return real_path(Storage, Dest, false);
  }

  SmallString<256> Storage;
  StringRef P = Path.toNullTerminatedStringRef(Storage);
  char Buffer[_MAXPATH];
  if (::OSGetFullPath(P.begin(), 1, Buffer, sizeof(Buffer)) != OS_EOK)
    return std::error_code(errno, std::generic_category());
  Dest.append(Buffer, Buffer + strlen(Buffer));
  return std::error_code();
}

} // end namespace fs

namespace path {

bool home_directory(SmallVectorImpl<char> &Result) {
  char Buffer[_MAXPATH];
  if (::OSGetUserDirectory(Buffer, sizeof(Buffer)) != OS_EOK)
    return false;
  Result.clear();
  Result.append(Buffer, Buffer + strlen(Buffer));
  return true;
}

bool user_config_directory(SmallVectorImpl<char> &Result) {
  if (!home_directory(Result))
    return false;
  append(Result, ".config");
  return true;
}

bool cache_directory(SmallVectorImpl<char> &Result) {
  char Buffer[_MAXPATH];
  if (::OSGetUserCacheDirectory(Buffer, sizeof(Buffer)) != OS_EOK)
    return false;
  Result.clear();
  Result.append(Buffer, Buffer + strlen(Buffer));
  return true;
}

void system_temp_directory(bool ErasedOnReboot, SmallVectorImpl<char> &Result) {
  char Buffer[_MAXPATH];
  oserr_t Status;
  if (ErasedOnReboot)
    Status = ::OSGetApplicationTemporaryDirectory(Buffer, sizeof(Buffer));
  else
    Status = ::OSGetApplicationDirectory(Buffer, sizeof(Buffer));

  Result.clear();
  if (Status == OS_EOK)
    Result.append(Buffer, Buffer + strlen(Buffer));
}

} // end namespace path
} // end namespace sys
} // end namespace llvm