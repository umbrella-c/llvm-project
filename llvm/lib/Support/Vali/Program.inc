//===- Vali/Program.inc - Vali Program Implementation ----------*- C++ -*-===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//
//
// This file provides the Vali specific implementation of the Program class.
//
//===----------------------------------------------------------------------===//

#include "llvm/ADT/StringExtras.h"
#include "llvm/Support/Errc.h"
#include "llvm/Support/Errno.h"
#include "llvm/Support/FileSystem.h"
#include "llvm/Support/Path.h"
#include "llvm/Support/raw_ostream.h"
#include <io.h>
#include <os/mollenos.h>
#include <os/services/process.h>
#include <signal.h>

namespace llvm {

ProcessInfo::ProcessInfo() : Pid(UUID_INVALID), Process(UUID_INVALID), ReturnCode(0) {}

ErrorOr<std::string> sys::findProgramByName(StringRef Name,
                                            ArrayRef<StringRef> Paths) {
  assert(!Name.empty() && "Must have a name!");
  if (Name.find_first_of("/\\") != StringRef::npos)
    return std::string(Name);

  SmallVector<StringRef, 2> PathExts;
  PathExts.push_back("");
  PathExts.push_back(".run");

  SmallVector<StringRef, 16> EnvironmentPaths;
  if (Paths.empty())
    if (const char *PathEnv = std::getenv("PATH")) {
      SplitString(PathEnv, EnvironmentPaths, ";");
      Paths = EnvironmentPaths;
    }

  for (StringRef Ext : PathExts) {
    for (StringRef Path : Paths) {
      if (Path.empty())
        continue;

      SmallString<256> FilePath(Path);
      sys::path::append(FilePath, Name);
      sys::path::append(FilePath, Ext);
      if (sys::fs::can_execute(FilePath))
        return std::string(FilePath.str());
    }
  }

  return errc::no_such_file_or_directory;
}

static bool argNeedsQuotes(StringRef Arg) {
  if (Arg.empty())
    return true;
  return StringRef::npos != Arg.find_first_of("\t \"&'()*<>\\`^|");
}

static std::string quoteSingleArg(StringRef Arg) {
  std::string Result;
  Result.push_back('"');

  while (!Arg.empty()) {
    size_t FirstNonBackslash = Arg.find_first_not_of('\\');
    size_t BackslashCount = FirstNonBackslash;
    if (FirstNonBackslash == StringRef::npos) {
      BackslashCount = Arg.size();
      Result.append(BackslashCount * 2, '\\');
      break;
    }

    if (Arg[FirstNonBackslash] == '"') {
      Result.append(BackslashCount * 2 + 1, '\\');
      Result.push_back('"');
    } else {
      Result.append(BackslashCount, '\\');
      Result.push_back(Arg[FirstNonBackslash]);
    }

    Arg = Arg.drop_front(FirstNonBackslash + 1);
  }

  Result.push_back('"');
  return Result;
}

ErrorOr<std::string> sys::flattenArgs(ArrayRef<StringRef> Args) {
  std::string Command;
  for (StringRef Arg : Args) {
    if (argNeedsQuotes(Arg))
      Command += quoteSingleArg(Arg);
    else
      Command += Arg;

    Command.push_back(' ');
  }
  return Command;
}

} // namespace llvm

using namespace llvm;
using namespace sys;

static bool Execute(ProcessInfo &PI, StringRef Program,
                    ArrayRef<StringRef> Args,
                    std::optional<ArrayRef<StringRef>> Env,
                    ArrayRef<std::optional<StringRef>> Redirects,
                    unsigned MemoryLimit, std::string *ErrMsg,
                    BitVector *AffinityMask, bool DetachProcess) {
  if (!sys::fs::can_execute(Program)) {
    if (ErrMsg)
      *ErrMsg = "program not executable";
    return false;
  }

  // can_execute may succeed by looking at Program + ".run".
  SmallString<256> ProgramStorage;
  if (!sys::fs::exists(Program))
    Program = Twine(Program + ".run").toStringRef(ProgramStorage);

  ErrorOr<std::string> Command = flattenArgs(Args);
  if (!Command) {
    if (ErrMsg)
      *ErrMsg = "failed to flatten command line";
    return false;
  }

  OSProcessOptions_t *Options = OSProcessOptionsNew();
  if (!Options) {
    if (ErrMsg)
      *ErrMsg = "failed to allocate process options";
    return false;
  }

  OSProcessOptionsSetArguments(Options, Command->c_str());

  if (MemoryLimit)
    OSProcessOptionsSetMemoryLimit(Options, MemoryLimit);

  if (!Redirects.empty()) {
    unsigned InheritFlags = PROCESS_INHERIT_ALL;
    int StdinFD = STDIN_FILENO;
    int StdoutFD = STDOUT_FILENO;
    int StderrFD = STDERR_FILENO;

    auto OpenRedirect = [](std::optional<StringRef> Path, int FD,
                           int &TargetFD) -> bool {
      if (!Path)
        return true;
      std::string File = Path->empty() ? "/dev/null" : std::string(*Path);
      int Flags = FD == STDIN_FILENO ? O_RDONLY : O_WRONLY | O_CREAT | O_TRUNC;
      TargetFD = ::open(File.c_str(), Flags, 0666);
      return TargetFD >= 0;
    };

    if (!OpenRedirect(Redirects[0], STDIN_FILENO, StdinFD) ||
        !OpenRedirect(Redirects[1], STDOUT_FILENO, StdoutFD) ||
        !OpenRedirect(Redirects[2], STDERR_FILENO, StderrFD)) {
      if (ErrMsg)
        *ErrMsg = "failed to open redirected file";
      OSProcessOptionsDelete(Options);
      return false;
    }

    OSProcessOptionsSetInheritance(Options, InheritFlags, StdinFD, StdoutFD,
                                   StderrFD);
  }

  OSProcessIdentity_t Identity;
  oserr_t Status = OSProcessSpawn(Program.begin(), Options, &Identity);
  OSProcessOptionsDelete(Options);

  if (Status != OS_EOK) {
    if (ErrMsg)
      *ErrMsg = "failed to spawn process";
    return false;
  }

  PI.Pid = Identity.Process;
  PI.Process = Identity.Process;
  return true;
}

static inline bool MakeErrMsg(std::string *ErrMsg, const std::string &Prefix,
                              int ErrNum = -1) {
  if (!ErrMsg)
    return true;
  if (ErrNum == -1)
    ErrNum = errno;
  *ErrMsg = Prefix + ": " + llvm::sys::StrError(ErrNum);
  return true;
}

ProcessInfo sys::Wait(const ProcessInfo &PI,
                      std::optional<unsigned> SecondsToWait, std::string *ErrMsg,
                      std::optional<ProcessStatistics> *ProcStat,
                      bool Polling) {
  assert(PI.Pid != UUID_INVALID && "invalid process handle to wait on");

  ProcessInfo WaitResult = PI;
  if (ProcStat)
    ProcStat->reset();

  size_t MilliSecondsToWait =
      SecondsToWait ? static_cast<size_t>(*SecondsToWait) * 1000 : 0;

  oserr_t Status =
      OSProcessJoin(PI.Pid, MilliSecondsToWait, &WaitResult.ReturnCode);
  if (Status == OS_ETIMEOUT) {
    if (!Polling && SecondsToWait && *SecondsToWait > 0) {
      Status = OSProcessSignal(PI.Pid, SIGKILL);
      if (Status != OS_EOK) {
        if (ErrMsg)
          MakeErrMsg(ErrMsg, "Failed to terminate timed-out program");
        WaitResult.ReturnCode = -2;
        return WaitResult;
      }
      (void)OSProcessJoin(PI.Pid, 0, &WaitResult.ReturnCode);
    } else {
      return ProcessInfo();
    }
  }
  return WaitResult;
}

std::error_code llvm::sys::ChangeStdinMode(fs::OpenFlags Flags) {
  if (!(Flags & fs::OF_Text))
    return ChangeStdinToBinary();
  return std::error_code();
}

std::error_code llvm::sys::ChangeStdoutMode(fs::OpenFlags Flags) {
  if (!(Flags & fs::OF_Text))
    return ChangeStdoutToBinary();
  return std::error_code();
}

std::error_code sys::ChangeStdinToBinary() { return std::error_code(); }

std::error_code sys::ChangeStdoutToBinary() { return std::error_code(); }

std::error_code
llvm::sys::writeFileWithEncoding(StringRef FileName, StringRef Contents,
                                 WindowsEncodingMethod Encoding /*unused*/) {
  std::error_code EC;
  llvm::raw_fd_ostream OS(FileName, EC, llvm::sys::fs::OpenFlags::OF_Text);
  if (EC)
    return EC;

  OS << Contents;
  if (OS.has_error())
    return make_error_code(errc::io_error);
  return EC;
}

bool llvm::sys::commandLineFitsWithinSystemLimits(StringRef Program,
                                                  ArrayRef<StringRef> Args) {
  static const size_t MaxCommandStringLength = 32768;
  SmallVector<StringRef, 8> FullArgs;
  FullArgs.push_back(Program);
  FullArgs.append(Args.begin(), Args.end());
  ErrorOr<std::string> Result = flattenArgs(FullArgs);
  if (!Result)
    return false;
  return (Result->size() + 1) <= MaxCommandStringLength;
}