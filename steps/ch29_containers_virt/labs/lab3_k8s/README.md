# Lab 29/3　部署到 Kubernetes

> **你会做出**：一个 1.4 MB 的镜像和一份清单（Deployment、Service、探针、requests／limits），部署到本机的 kind 集群，并在节点上看到每个字段对应的内核机制。  
> **难度**：★★☆☆（主要是写 YAML 和读现象）  
> **需要先会**：本章第 6、7 节；会用 `docker` 的基本命令

## 目标

```
✓ 第 1 步：镜像 1391 KB，用户 65532:65532
✓ 第 2 步：2 个 pod：memory.max=32Mi，CPU 20000/100000，Burstable，oom_score_adj=999
✓ 第 3 步：Service 10.96.34.51 的请求分到两个 pod
✓ 第 4 步：readiness 失败只是摘掉后端，liveness 失败才重启容器
✓ 第 5 步：CPU 超额被节流（nr_throttled 0 -> 16），内存超额被杀（OOMKilled，退出码 137）
```

## 准备

这个 lab 在**你的电脑上**跑，不进 QEMU。需要 `gcc`、Docker（守护进程要在运行）、[kind](https://kind.sigs.k8s.io/) 和 `kubectl`。本书用的版本是 kind 0.31.0、节点镜像 `kindest/node:v1.34.3`、kubectl 1.34.3。节点镜像下载约 400 MB，解开约 1.35 GB；集群跑起来后 Docker 一共占约 3 GB。

```sh
kind create cluster --name lkd --image kindest/node:v1.34.3   # 镜像已下载时约 20 秒
./env/lab test ch29/3
```

做完用 `kind delete cluster --name lkd` 删掉。

上面就是普通电脑（比如装了 Docker 的 Ubuntu 24.04，cgroup v2）要做的全部。缺工具、Docker 没启动或者没有集群时，测试打印以「– 跳过」开头的一行并以退出码 77 结束：这表示**没有测**，不是你的答案错了。做第 1 步（`./env/lab test ch29/3 1`）只需要 `gcc` 和 Docker。

**本书验证环境和你的不一样**：它的宿主机是 cgroup v1。下面出现的 cgroup v2 文件路径是在 QEMU 虚拟机里单独读过的，**kind 在 v2 宿主机上的整套流程未在本环境验证**。k3s、minikube 也未验证。

### 只有建集群卡住时才需要

有些受限的云沙箱里 root 没有 `CAP_SYS_RESOURCE`，建集群会卡住，kubelet 日志里是 `can't get final child's PID`。只在这种情况下，删掉集群后带上额外的配置重建（本书的验证环境需要它；代价是节点上 `oom_score_adj` 的负值被压成 0）：

```sh
kind delete cluster --name lkd
kind create cluster --name lkd --image kindest/node:v1.34.3 \
  --config steps/ch29_containers_virt/labs/lab3_k8s/kind-restricted.yaml
```

给定的服务是 `user/server.c`，不用改：

| 路径 | 作用 |
|---|---|
| `/healthz`、`/hang` | 存活探针看的；`/hang` 让它开始返回 500 |
| `/readyz`、`/ready/off`、`/ready/on` | 就绪探针 |
| `/info` | 内核给这个容器的限额 |
| `/burn?毫秒`、`/eat?MiB` | 用掉 CPU、内存 |

测试每次用一个独立的 namespace，跑完删掉；加 `KEEP=1` 保留下来自己看。

## 第 1 步　做镜像

**做什么**：写 `Dockerfile`：镜像里只有静态编译的 `server`，用非 root 用户运行。

**为什么**：容器里不需要发行版。东西越少，攻击面越小，拉取越快。

**动手**：`FROM scratch`、`COPY`、`USER`、`ENTRYPOINT`。测试会先在当前目录编译出 `server` 再 `docker build`。

**你应该看到**：`✓ 第 1 步：镜像 1391 KB，用户 65532:65532`

## 第 2 步　Deployment 和 requests／limits

**做什么**：`k8s.yaml` 里写 Deployment `web`：2 个副本，requests `50m`／`16Mi`，limits `200m`／`32Mi`。

**为什么**：这四个数最后变成 cgroup 文件和 OOM 分数。

**动手**：镜像名写 `lkd/web:1`（测试会换成它自己的标签），`imagePullPolicy: Never`，因为镜像是用 `kind load` 塞进节点的，没有仓库可拉。

**你应该看到**：`✓ 第 2 步：2 个 pod：memory.max=32Mi，CPU 20000/100000，Burstable，oom_score_adj=999`

## 第 3 步　Service

**做什么**：Service `web`：80 端口转到 pod 的 8080。

**为什么**：pod 会被删掉重建，地址会变；Service 给一个不变的地址。

**动手**：`selector` 要和 pod 的标签一致。集群内部地址从你的电脑访问不到，测试从节点里 `curl`。

**你应该看到**：`✓ 第 3 步：Service … 的请求分到两个 pod`

## 第 4 步　两种探针

**做什么**：readiness 探 `/readyz`，每 2 秒一次，失败 1 次算没就绪；liveness 探 `/healthz`，每 2 秒一次，连续 3 次失败重启。

**为什么**：两者后果完全不同。把依赖（数据库）检查放进 liveness，数据库一抖，所有 pod 一起重启。

**动手**：`readinessProbe`、`livenessProbe`、`httpGet`、`periodSeconds`、`failureThreshold`。顺手加 `terminationGracePeriodSeconds: 10`。

**你应该看到**：`✓ 第 4 步：readiness 失败只是摘掉后端，liveness 失败才重启容器`

## 第 5 步　撞限额

**做什么**：不用写新东西。测试让一个 pod 忙 1.5 秒，再让它吃 64 MiB。

**为什么**：限额写在清单里不等于生效，要看内核的计数和容器的退出原因。

**动手**：先自己猜两个结果，再跑测试；想手动试，在节点里 `curl` 那个 pod 的 `/burn?1500`、`/info`、`/eat?64`。

**你应该看到**：`✓ 第 5 步：CPU 超额被节流（nr_throttled 0 -> 16），内存超额被杀（OOMKilled，退出码 137）`

137 = 128 + 9（SIGKILL）。是内核在容器的 cgroup 里杀的，kubelet 只是发现后记下原因并重启。

## 做完了？

`KEEP=1 ./env/lab test ch29/3` 之后到节点里看（namespace 名字用 `kubectl get ns` 查）：

```sh
docker exec lkd-control-plane sh -c 'p=$(pgrep -nx server); cat /proc/$p/cgroup; cat /proc/$p/oom_score_adj; ls -l /proc/$p/ns'
```

本环境（v1）里 cgroup 路径形如 `…/kubelet-kubepods-burstable.slice/…-pod<uid>.slice/cri-containerd-<id>.scope`：QoS 类、pod、容器各是一层组。同一 pod 的 `pause` 进程和 `server` 的 `net` namespace 号相同；`server` 的 `user` namespace 和节点 `/proc/1` 的相同，也就是说默认**没有**用 user namespace。

### 字段对应到内核

| 清单里的字段 | 落到哪里 | v1 文件 | v2 文件 |
|---|---|---|---|
| `limits.memory: 32Mi` | cgroup 硬上限，超了组内 OOM | `memory.limit_in_bytes` | `memory.max` |
| `limits.cpu: 200m` | CFS 配额：每 100 ms 跑 20 ms | `cpu.cfs_quota_us` | `cpu.max` |
| `requests.cpu: 50m` | 抢 CPU 时的权重 | `cpu.shares` = 51 | `cpu.weight`（换算随 runc 版本不同，旧公式得 2） |
| `requests.memory: 16Mi` | 只给调度器算节点装不装得下，并影响 OOM 分数 | 无 | 无（默认不设 `memory.min`） |
| QoS = Burstable | `oom_score_adj` = 1000 − 1000×请求内存／节点内存（夹在 3 到 999） | `/proc/<pid>/oom_score_adj` | 同左 |
| 一个 pod | 共享 net、IPC、UTS namespace（由 `pause` 进程持有） | `/proc/<pid>/ns` | 同左 |
| `USER 65532` | 进程的 uid | `/proc/<pid>/status` | 同左 |
| 探针 | **不是内核机制**：kubelet 自己发 HTTP 请求 | | |
| Service | 节点上 kube-proxy 写的 netfilter 规则做地址转换（[第 28 章](../../../ch28_net/README.md)） | | |

## 想更进一步

- 删掉 `limits.cpu`、保留 request，重新部署后访问 `/burn?1500`：`nr_throttled` 不再增加。很多团队就是这么做的。
- 把 requests 设得和 limits 相同，看 QoS 和 `oom_score_adj` 变成什么。
- 去掉 `server.c` 里的 `signal(SIGTERM, …)`，重做镜像，`kubectl delete pod` 要等多久？

回到：[第 29 章](../../README.md)
