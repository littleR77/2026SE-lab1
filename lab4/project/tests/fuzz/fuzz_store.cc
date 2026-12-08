// Copyright 2026 R
// AFL++ 模糊测试入口：把输入当作客户端上传给服务器的数据文件。
// 服务器收到 PUT 后只做 Store::Parse 检查，然后就会在这份数据上
// 运行定时调度、统计和审核，所以这里按同样的顺序调用。
#include <cstdio>
#include <iostream>
#include <iterator>
#include <string>
#include <vector>

#include "service/system.h"

#ifdef __AFL_HAVE_MANUAL_CONTROL
#include <unistd.h>  // afl 的宏里用到 read()
#endif

#ifndef __AFL_FUZZ_TESTCASE_LEN
// 不用 afl 编译时（复现崩溃）从文件或标准输入读一次。
#define __AFL_FUZZ_INIT() void Unused()
#define __AFL_INIT() \
  do {               \
  } while (0)
#endif

__AFL_FUZZ_INIT();

namespace {

void RunOne(const std::string& input) {
  using ticketing::Actor;
  using ticketing::Role;
  ticketing::System sys(ticketing::MakeTime(2026, 12, 1, 9, 0));
  if (!sys.store.Parse(input).ok()) return;
  // 与服务器的 Tick 一样：按服务器时钟运行调度。
  sys.clock.Set(ticketing::MakeTime(2026, 12, 20, 9, 0));
  sys.scheduler.RunDue();

  const Actor admin{1, Role::kAdmin};
  ticketing::Counts counts;
  sys.stats.PlatformCounts(admin, &counts);
  std::vector<std::pair<std::string, int>> by_category;
  sys.stats.OccupiedByCategory(admin, &by_category);
  std::vector<const ticketing::Activity*> found;
  sys.queries.Search(admin, ticketing::ActivityFilter(), &found);
  const std::vector<ticketing::Activity> activities =
      sys.store.data().activities;
  for (const ticketing::Activity& activity : activities) {
    const Actor owner{activity.organizer_id, Role::kOrganizer};
    sys.stats.ActivityCounts(owner, activity.id, &counts);
    std::vector<ticketing::RosterRow> roster;
    sys.stats.Roster(owner, activity.id, &roster);
    sys.queries.FirstStart(activity.id);
  }
  const std::vector<ticketing::ChangeRequest> changes =
      sys.store.data().change_requests;
  for (const ticketing::ChangeRequest& change : changes) {
    int promoted = 0;
    sys.reviews.ApproveChange(admin, change.id, &promoted);
  }
  for (const ticketing::Activity& activity : activities) {
    const Actor owner{activity.organizer_id, Role::kOrganizer};
    ticketing::CancelImpact impact;
    sys.activities.CancelActivity(owner, activity.id, "fuzz", &impact);
  }
  // 保存后能原样读回。
  const std::string saved = sys.store.Serialize();
  ticketing::Store again;
  if (!again.Parse(saved).ok() || again.Serialize() != saved) {
    std::fprintf(stderr, "round trip mismatch\n");
    __builtin_trap();
  }
}

}  // namespace

int main(int argc, char** argv) {
#ifdef __AFL_HAVE_MANUAL_CONTROL
  __AFL_INIT();
  unsigned char* buffer = __AFL_FUZZ_TESTCASE_BUF;
  while (__AFL_LOOP(1000)) {
    const int length = __AFL_FUZZ_TESTCASE_LEN;
    RunOne(std::string(reinterpret_cast<const char*>(buffer),
                       static_cast<size_t>(length)));
  }
#else
  std::string input;
  if (argc > 1) {
    FILE* file = std::fopen(argv[1], "rb");
    if (file == nullptr) return 1;
    char chunk[4096];
    size_t n = 0;
    while ((n = std::fread(chunk, 1, sizeof(chunk), file)) > 0) {
      input.append(chunk, n);
    }
    std::fclose(file);
  } else {
    input.assign(std::istreambuf_iterator<char>(std::cin),
                 std::istreambuf_iterator<char>());
  }
  RunOne(input);
#endif
  return 0;
}
