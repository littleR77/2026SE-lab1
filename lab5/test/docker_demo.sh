#!/bin/bash
# 离线构建镜像、启动容器并检查就绪状态。set -x 会打印实际执行的每条命令，行首为 +。
# 用法（在 WSL 的 lab5 目录下）：bash test/docker_demo.sh
if [ -n "$(docker ps -aq -f name=^course-lab$)$(docker volume ls -q -f name=^course-data$)" ]; then
  echo '已有名为 course-lab 的容器或 course-data 的数据卷，请先处理后再运行。'
  exit 1
fi
trap 'docker rm -f course-lab > /dev/null; docker volume rm course-data > /dev/null' EXIT
# 令牌只放在环境变量里，docker run 按变量名传入，所以命令和输出中都不会出现它的值。
export COURSE_BOOTSTRAP_TOKEN
COURSE_BOOTSTRAP_TOKEN=$(python3 -c 'import secrets; print(secrets.token_urlsafe(32))')
{ set -x; } 2> /dev/null
docker build -q --no-cache --network=none --pull=false --platform linux/amd64 -t lab5:local code
docker images lab5 --format 'table {{.Repository}}\t{{.Tag}}\t{{.Size}}'
docker run -d --name course-lab -p 127.0.0.1:8080:8080 --mount source=course-data,target=/data -e COURSE_BOOTSTRAP_TOKEN lab5:local
{ set +x; sleep 1; set -x; } 2> /dev/null
docker ps --format 'table {{.Names}}\t{{.Image}}\t{{.Status}}\t{{.Ports}}'
docker exec course-lab ls -l /data
curl -i -w '\n' http://127.0.0.1:8080/v1/ready
docker logs course-lab
{ set +x; } 2> /dev/null
