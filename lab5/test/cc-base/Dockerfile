# 课程的 C++ 基础镜像 coursejudge/cc:debian13 没有公开，本机拉不到。
# 这里用 Debian 13 加 g++ 做一个同名的替代镜像，只供本机构建和自测。
#   docker build -t coursejudge/cc:debian13 test/cc-base
FROM debian:trixie-slim
RUN apt-get update \
 && apt-get install -y --no-install-recommends g++ \
 && rm -rf /var/lib/apt/lists/*
