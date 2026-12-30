# 活动票务与报名系统的 HTTP 接口服务（实验五）。
# 构建和运行都不需要联网：没有第三方依赖，两个基础镜像都由评测机离线提供。

# 第一阶段：编译。
# 不确定基础镜像里有没有 CMake，所以只用 g++ 和 shell；
# 最多同时编译两个文件，减少内存占用。
FROM coursejudge/cc:debian13 AS build
WORKDIR /build
COPY src/ ./src/
RUN mkdir obj \
 && find src/common src/domain src/data src/service src/http src/api \
      src/net/socket.cc -name '*.cc' \
    | xargs -P 2 -I{} sh -c \
      'g++ -std=c++17 -O2 -Isrc -c "$1" -o "obj/$(basename "$1" .cc).o"' _ {} \
 && g++ -static-libstdc++ -static-libgcc obj/*.o -o ticketing_api

# 第二阶段：只保留可执行文件，镜像里没有编译器和源码。
FROM debian:trixie-slim
# 用普通用户运行，数据目录归它所有。
RUN useradd --uid 10001 --no-create-home --shell /usr/sbin/nologin appuser \
 && mkdir -p /data \
 && chown appuser:appuser /data
COPY --from=build /build/ticketing_api /usr/local/bin/ticketing_api
USER appuser
# 账号和票种都保存在 /data，运行时把数据卷挂载到这里。
# 初始化令牌在启动容器时用环境变量 COURSE_BOOTSTRAP_TOKEN 传入。
EXPOSE 8080
CMD ["ticketing_api", "--port", "8080", "--data", "/data/ticketing.txt"]
