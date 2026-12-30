// Copyright 2026 R
// 业务操作的返回结果：是否成功、失败的类别，以及给用户看的说明。
#ifndef COMMON_STATUS_H_
#define COMMON_STATUS_H_

#include <string>
#include <utility>

namespace ticketing {

// 失败的类别。桌面界面只显示文字说明，HTTP 接口按类别选择状态码。
enum class StatusCode {
  kOk,
  kFailed,       // 当前状态不允许等一般业务错误
  kInvalid,      // 输入内容不合规
  kForbidden,    // 没有权限
  kNotFound,     // 对象不存在
  kConflict,     // 与已有数据冲突
  kUnavailable,  // 数据没能写入磁盘
};

class Status {
 public:
  static Status Ok(std::string message = "") {
    return Status(StatusCode::kOk, std::move(message));
  }
  static Status Error(std::string message) {
    return Status(StatusCode::kFailed, std::move(message));
  }
  static Status Error(StatusCode code, std::string message) {
    return Status(code, std::move(message));
  }

  bool ok() const { return code_ == StatusCode::kOk; }
  StatusCode code() const { return code_; }
  const std::string& message() const { return message_; }

 private:
  Status(StatusCode code, std::string message)
      : code_(code), message_(std::move(message)) {}

  StatusCode code_;
  std::string message_;
};

}  // namespace ticketing

#endif  // COMMON_STATUS_H_
