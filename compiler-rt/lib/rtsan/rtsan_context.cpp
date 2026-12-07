//===--- rtsan_context.cpp - Realtime Sanitizer -----------------*- C++ -*-===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//
//
//===----------------------------------------------------------------------===//
#include "rtsan/rtsan_context.h"

#include "sanitizer_common/sanitizer_placement_new.h"

#include <pthread.h>
#include <stddef.h>

using namespace __sanitizer;
using namespace __rtsan;

alignas(Context) static char context_storage[sizeof(Context)];
static Context *context = nullptr;

__rtsan::Context::Context(size_t tls_capacity) : tls_(tls_capacity) {}

Expected<void, Context::PushError> __rtsan::Context::RealtimePush() {
  const ThreadId thread_id = GetTid();
  auto depths = tls_.Search(thread_id);
  if (depths.HasValue()) {
    depths.Value()->realtime++;
    return {};
  }

  // If we're here, we must have overflowed, so we can ignore the
  // internal error kind (which could also be KeyAlreadyExists).
  // TODO see if there's a more elegant way to do this.
  const auto result =
      tls_.Insert(thread_id, Depths{.realtime = 1, .bypass = 0});
  if (!result.HasValue())
    return Unexpected{Context::PushError::Overflow};

  return {};
}

Expected<void, Context::PopError> __rtsan::Context::RealtimePop() {
  const ThreadId thread_id = GetTid();
  auto depths = tls_.Search(thread_id);
  if (!depths.HasValue() || depths.Value()->realtime == 0)
    return Unexpected{Context::PopError::Underflow};

  depths.Value()->realtime--;
  if (canCleanup(*depths.Value()))
    return cleanup(thread_id);
  return {};
}

Expected<void, Context::PushError> __rtsan::Context::BypassPush() {
  const ThreadId thread_id = GetTid();
  auto depths = tls_.Search(thread_id);
  if (depths.HasValue()) {
    depths.Value()->bypass++;
    return {};
  }
  const auto result =
      tls_.Insert(thread_id, Depths{.realtime = 0, .bypass = 1});
  if (!result.HasValue())
    return Unexpected{Context::PushError::Overflow};
  return {};
}

Expected<void, Context::PopError> __rtsan::Context::BypassPop() {
  const ThreadId thread_id = GetTid();
  auto depths = tls_.Search(thread_id);
  if (!depths.HasValue() || depths.Value()->bypass == 0)
    return Unexpected{Context::PopError::Underflow};

  depths.Value()->bypass--;
  if (canCleanup(*depths.Value()))
    return cleanup(thread_id);
  return {};
}

bool __rtsan::Context::InRealtimeContext() const {
  const auto depths = tls_.Search(GetTid());
  if (!depths.HasValue())
    return false;
  return depths.Value()->realtime > 0;
}

bool __rtsan::Context::IsBypassed() const {
  const auto depths = tls_.Search(GetTid());
  if (!depths.HasValue())
    return false;
  return depths.Value()->bypass > 0;
}

bool __rtsan::Context::canCleanup(const Depths &depths) {
  return depths.realtime == 0 && depths.bypass == 0;
}

Expected<void, Context::PopError>
__rtsan::Context::cleanup(const ThreadId &thread_id) {
  const auto result = tls_.Remove(thread_id);
  if (!result.HasValue())
    return Unexpected{Context::PopError::CleanupFailed};
  return {};
}

void __rtsan::InitializeContext() {
  CHECK_EQ(context, nullptr);
  context = new (context_storage) Context();
}

Context &__rtsan::GetContext() {
  DCHECK_NE(context, nullptr);
  return *context;
}
