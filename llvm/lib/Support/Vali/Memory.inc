//===- Vali/Memory.inc - Vali Memory Implementation ------------*- C++ -*-===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//
//
// This file provides the Vali specific implementation of various memory
// management utilities.
//
//===----------------------------------------------------------------------===//

#include "llvm/Support/ErrorHandling.h"
#include "llvm/Support/Process.h"
#include <os/memory.h>
#include <os/mollenos.h>

namespace {

unsigned getValiProtectionFlags(unsigned Flags) {
  unsigned Result = 0;
  if (Flags & llvm::sys::Memory::MF_READ)
    Result |= MEMORY_READ;
  if (Flags & llvm::sys::Memory::MF_WRITE)
    Result |= MEMORY_WRITE;
  if (Flags & llvm::sys::Memory::MF_EXEC)
    Result |= MEMORY_EXECUTABLE;
  return Result;
}

size_t getPageSize() {
  OSSystemMemoryInfo_t MemInfo;
  size_t BytesQueried;
  if (OSSystemQuery(OSSYSTEMQUERY_MEMINFO, &MemInfo, sizeof(MemInfo),
                    &BytesQueried) != OS_EOK)
    return 0x1000;
  return MemInfo.PageSizeBytes;
}

} // namespace

namespace llvm {
namespace sys {

MemoryBlock Memory::allocateMappedMemory(size_t NumBytes,
                                         const MemoryBlock *const NearBlock,
                                         unsigned Flags,
                                         std::error_code &EC) {
  EC = std::error_code();
  if (NumBytes == 0)
    return MemoryBlock();

  static const size_t PageSize = getPageSize();
  const size_t NumPages = (NumBytes + PageSize - 1) / PageSize;

  uintptr_t Start = NearBlock
                       ? reinterpret_cast<uintptr_t>(NearBlock->base()) +
                             NearBlock->allocatedSize()
                       : 0;
  if (Start && Start % PageSize)
    Start += PageSize - Start % PageSize;

  unsigned Protect = MEMORY_COMMIT | getValiProtectionFlags(Flags);
  void *PA = nullptr;
  if (::MemoryAllocate(reinterpret_cast<void *>(Start), NumPages * PageSize,
                       Protect, &PA) != OS_EOK)
    return MemoryBlock();

  MemoryBlock Result;
  Result.Address = PA;
  Result.AllocatedSize = NumPages * PageSize;
  Result.Flags = Flags;

  if (Flags & MF_EXEC)
    Memory::InvalidateInstructionCache(Result.Address, Result.AllocatedSize);

  return Result;
}

std::error_code Memory::releaseMappedMemory(MemoryBlock &M) {
  if (M.Address == nullptr || M.AllocatedSize == 0)
    return std::error_code();

  if (::MemoryFree(M.Address, M.AllocatedSize) != OS_EOK)
    return std::error_code();

  M.Address = nullptr;
  M.AllocatedSize = 0;
  return std::error_code();
}

std::error_code Memory::protectMappedMemory(const MemoryBlock &M,
                                            unsigned Flags) {
  if (M.Address == nullptr || M.AllocatedSize == 0)
    return std::error_code();

  unsigned Protect = getValiProtectionFlags(Flags);
  unsigned Previous = 0;
  if (::MemoryProtect(M.Address, M.AllocatedSize, Protect, &Previous) != OS_EOK)
    return std::error_code();

  if (Flags & MF_EXEC)
    Memory::InvalidateInstructionCache(M.Address, M.AllocatedSize);

  return std::error_code();
}

void Memory::InvalidateInstructionCache(const void *Addr, size_t Len) {
  ::FlushHardwareCache(CACHE_INSTRUCTION, const_cast<void *>(Addr), Len);
}

} // namespace sys
} // namespace llvm