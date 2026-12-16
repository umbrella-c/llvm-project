//===- Vali/Process.inc - Vali Process Implementation ----------*- C++ -*-===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//
//
// This file provides the Vali specific implementation of the Process class.
//
//===----------------------------------------------------------------------===//

#include "llvm/ADT/Hashing.h"
#include "llvm/Support/ErrorHandling.h"
#include <io.h>
#include <malloc.h>
#include <os/mollenos.h>
#include <os/services/process.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>

using namespace llvm;
using namespace sys;

Process::Pid Process::getProcessId() {
  static_assert(sizeof(Pid) >= sizeof(uuid_t),
                "Process::Pid should be big enough to store uuid_t");
  return Pid(::OSProcessCurrentID());
}

static unsigned computePageSize() {
  OSSystemMemoryInfo_t MemInfo;
  size_t BytesQueried;
  if (OSSystemQuery(OSSYSTEMQUERY_MEMINFO, &MemInfo, sizeof(MemInfo),
                    &BytesQueried) != OS_EOK)
    return 0x1000;
  return static_cast<unsigned>(MemInfo.PageSizeBytes);
}

Expected<unsigned> Process::getPageSize() {
  static unsigned PageSize = computePageSize();
  return PageSize;
}

size_t Process::GetMallocUsage() {
  struct mallinfo MI;
  MI = ::mallinfo();
  return MI.uordblks;
}

void Process::GetTimeUsage(TimePoint<> &Elapsed,
                           std::chrono::nanoseconds &UserTime,
                           std::chrono::nanoseconds &SysTime) {
  struct timespec ProcessTime;
  struct timespec SystemTime;
  timespec_get(&ProcessTime, TIME_PROCESS);
  timespec_get(&SystemTime, TIME_MONOTONIC);
  Elapsed = std::chrono::system_clock::now();
  UserTime = std::chrono::nanoseconds(ProcessTime.tv_sec * NSEC_PER_SEC +
                                      ProcessTime.tv_nsec);
  SysTime = std::chrono::nanoseconds(SystemTime.tv_sec * NSEC_PER_SEC +
                                     SystemTime.tv_nsec);
}

void Process::PreventCoreFiles() { coreFilesPrevented = true; }

std::optional<std::string> Process::GetEnv(StringRef Name) {
  std::string NameStr = Name.str();
  const char *Val = ::getenv(NameStr.c_str());
  if (!Val)
    return std::nullopt;
  return std::string(Val);
}

std::error_code Process::FixupStandardFileDescriptors() {
  return std::error_code();
}

std::error_code Process::SafelyCloseFileDescriptor(int FD) {
  if (::close(FD) < 0)
    return std::error_code(errno, std::generic_category());
  return std::error_code();
}

bool Process::StandardInIsUserInput() {
  return FileDescriptorIsDisplayed(STDIN_FILENO);
}

bool Process::StandardOutIsDisplayed() {
  return FileDescriptorIsDisplayed(STDOUT_FILENO);
}

bool Process::StandardErrIsDisplayed() {
  return FileDescriptorIsDisplayed(STDERR_FILENO);
}

bool Process::FileDescriptorIsDisplayed(int FD) { return ::isatty(FD); }

static unsigned getColumns(int FileID) {
  if (const char *ColumnsStr = std::getenv("COLUMNS")) {
    int Columns = std::atoi(ColumnsStr);
    if (Columns > 0)
      return static_cast<unsigned>(Columns);
  }
  return 0;
}

unsigned Process::StandardOutColumns() {
  if (!StandardOutIsDisplayed())
    return 0;
  return getColumns(STDOUT_FILENO);
}

unsigned Process::StandardErrColumns() {
  if (!StandardErrIsDisplayed())
    return 0;
  return getColumns(STDERR_FILENO);
}

static bool terminalHasColors(int FD) { return false; }

bool Process::FileDescriptorHasColors(int FD) {
  return FileDescriptorIsDisplayed(FD) && terminalHasColors(FD);
}

bool Process::StandardOutHasColors() {
  return FileDescriptorHasColors(STDOUT_FILENO);
}

bool Process::StandardErrHasColors() {
  return FileDescriptorHasColors(STDERR_FILENO);
}

void Process::UseANSIEscapeCodes(bool /*enable*/) {}

bool Process::ColorNeedsFlush() { return false; }

const char *Process::OutputColor(char Code, bool Bold, bool BG) {
  return colorcodes[BG ? 1 : 0][Bold ? 1 : 0][Code & 7];
}

const char *Process::OutputBold(bool BG) { return "\033[1m"; }

const char *Process::OutputReverse() { return "\033[7m"; }

const char *Process::ResetColor() { return "\033[0m"; }

unsigned Process::GetRandomNumber() {
  const auto Now = std::chrono::high_resolution_clock::now();
  auto Seed = hash_combine(Now.time_since_epoch().count(),
                           ::OSProcessCurrentID());
  static int X = (static_cast<void>(::srand(static_cast<unsigned>(Seed))), 0);
  (void)X;
  return static_cast<unsigned>(::rand());
}

[[noreturn]] void Process::ExitNoCleanup(int RetCode) { _Exit(RetCode); }