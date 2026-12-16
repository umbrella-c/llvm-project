//===- Vali/Threading.inc - Vali Threading Implementation ------*- C++ -*-===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//
//
// This file provides the Vali specific implementation of Threading functions.
//
//===----------------------------------------------------------------------===//

#include "llvm/ADT/SmallString.h"
#include "llvm/ADT/StringRef.h"
#include "llvm/ADT/Twine.h"
#include "llvm/Support/Errno.h"
#include "llvm/Support/ErrorHandling.h"
#include "llvm/Support/thread.h"
#include <os/mollenos.h>
#include <os/threads.h>
#include <threads.h>

static inline bool MakeErrMsg(std::string *ErrMsg, const std::string &Prefix,
                              int ErrNum = -1) {
  if (!ErrMsg)
    return true;
  if (ErrNum == -1)
    ErrNum = errno;
  *ErrMsg = Prefix + ": " + llvm::sys::StrError(ErrNum);
  return true;
}

[[noreturn]] static inline void ReportErrnumFatal(const char *Msg, int ErrNum) {
  std::string ErrMsg;
  MakeErrMsg(&ErrMsg, Msg, ErrNum);
  llvm::report_fatal_error(llvm::Twine(ErrMsg));
}

namespace {

struct ThreadInfo {
  void *(*UserFn)(void *);
  void *UserData;
};

int ExecuteOnThreadDispatch(void *Arg) {
  std::unique_ptr<ThreadInfo> TI(static_cast<ThreadInfo *>(Arg));
  TI->UserFn(TI->UserData);
  return 0;
}

} // namespace

namespace llvm {

thrd_t llvm_execute_on_thread_impl(void *(*ThreadFunc)(void *), void *Arg,
                                   std::optional<unsigned> StackSizeInBytes) {
  auto TI = std::make_unique<ThreadInfo>(ThreadInfo{ThreadFunc, Arg});
  thrd_t Thread;
  int Res = ::thrd_create(&Thread, ExecuteOnThreadDispatch, TI.get());
  if (Res != thrd_success)
    ReportErrnumFatal("thrd_create failed", Res);
  TI.release();
  return Thread;
}

void llvm_thread_detach_impl(thrd_t Thread) {
  int ErrNum = ::thrd_detach(Thread);
  if (ErrNum != thrd_success)
    ReportErrnumFatal("thrd_detach failed", ErrNum);
}

void llvm_thread_join_impl(thrd_t Thread) {
  int ErrNum = ::thrd_join(Thread, nullptr);
  if (ErrNum != thrd_success)
    ReportErrnumFatal("thrd_join failed", ErrNum);
}

thrd_t llvm_thread_get_id_impl(thrd_t Thread) { return Thread; }

thrd_t llvm_thread_get_current_id_impl() { return ::thrd_current(); }

} // namespace llvm

uint64_t llvm::get_threadid() { return static_cast<uint64_t>(::thrd_current()); }

static constexpr uint32_t get_max_thread_name_length_impl() { return 64; }

uint32_t llvm::get_max_thread_name_length() {
  return get_max_thread_name_length_impl();
}

void llvm::set_thread_name(const Twine &Name) {
  SmallString<64> Storage;
  StringRef NameStr = Name.toNullTerminatedStringRef(Storage);

  if (get_max_thread_name_length() > 0)
    NameStr = NameStr.take_back(get_max_thread_name_length());
  ::ThreadsSetName(NameStr.data());
}

void llvm::get_thread_name(SmallVectorImpl<char> &Name) {
  Name.clear();
  char Buffer[get_max_thread_name_length_impl()] = {0};
  if (::ThreadsGetName(Buffer, sizeof(Buffer)) == OS_EOK)
    Name.append(Buffer, Buffer + strlen(Buffer));
}

void llvm::ThreadPoolStrategy::apply_thread_strategy(
    unsigned ThreadPoolNum) const {}

llvm::BitVector llvm::get_thread_affinity_mask() { return {}; }

unsigned llvm::get_cpus() { return 1; }

static int computeHostNumHardwareThreads() {
  OSSystemCPUInfo_t CPUInfo;
  size_t BytesQueried;
  if (OSSystemQuery(OSSYSTEMQUERY_CPUINFO, &CPUInfo, sizeof(CPUInfo),
                    &BytesQueried) != OS_EOK)
    return 1;
  return static_cast<int>(CPUInfo.NumberOfProcessors);
}

int llvm::get_physical_cores() {
  OSSystemCPUInfo_t CPUInfo;
  size_t BytesQueried;
  if (OSSystemQuery(OSSYSTEMQUERY_CPUINFO, &CPUInfo, sizeof(CPUInfo),
                    &BytesQueried) != OS_EOK)
    return 1;
  return static_cast<int>(CPUInfo.NumberOfActiveCores);
}