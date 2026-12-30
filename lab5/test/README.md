# 实验五测试材料

这个文件夹不随提交包上交，提交包只有 `report.pdf` 和 `code/`。

| 文件 | 作用 |
| --- | --- |
| `cc-base/Dockerfile` | 本机替代的 C++ 基础镜像。课程的 `coursejudge/cc:debian13` 没有公开，这里用 Debian 13 加 g++ 代替 |
| `selftest.sh` | 按手册第 4 部分的场景逐步调用接口，打印操作、预期和实际结果；密码和令牌已遮蔽，可以直接截图 |
| `docker_demo.sh` | 离线构建、启动容器、就绪检查，打印实际执行的命令，用于报告第 3 部分的截图 |
| `contract_test.py` | 黑盒测试：每个响应都按公共约定的 YAML 校验，另外覆盖错误处理、并发、同卷重建、写入时强制结束 |
| `screenshots/` | 报告中的截图，都是在 Windows Terminal 中实际运行后截取的 |
| `logs/` | 最近一次运行的输出，以及公开评测的报告 |

## 运行

Docker 装在 WSL 的 Ubuntu 里，需要 root 权限。在 PowerShell 中先进入 `lab5` 目录：

```powershell
# 第一次使用：准备替代的基础镜像（需要联网，本机已经做过）
wsl -u root -- docker build -t coursejudge/cc:debian13 test/cc-base

# 离线构建镜像
wsl -u root -- docker build --network=none --pull=false --platform linux/amd64 -t lab5:local code

# 构建、启动和就绪检查
wsl -u root -- bash test/docker_demo.sh

# 接口自测；末尾的数字表示只显示某一部分，方便分段截图
wsl -u root -- bash test/selftest.sh
wsl -u root -- bash test/selftest.sh 1

# 黑盒测试，约 10 秒
wsl -u root -- python3 test/contract_test.py --image lab5:local
```

自测的四个部分：1 空库初始化与登录，2 普通账号与权限，3 业务记录与权限，4 同卷重建。

每个脚本都使用随机的令牌和密码、独立的容器和数据卷，结束后自动删除，不会动到其他容器。

如果按 `code/README.md` 手动启动容器，请保持一个 WSL 终端开着：WSL 空闲一会儿就会自动关闭，容器也会跟着停。数据卷里的数据不受影响。
