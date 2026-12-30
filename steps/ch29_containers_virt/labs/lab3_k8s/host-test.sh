# host-test.sh [last step]   Runs on your computer, in a copy of your folder.
# Needs gcc, docker and a kind cluster:  kind create cluster --name lkd
# CLUSTER=name uses another one. KEEP=1 leaves the namespace for you to look at.
# Exit code 77: something above is missing, nothing was tested.
last=${1:-5}
cluster=${CLUSTER:-lkd}
node=$cluster-control-plane
# one namespace per run, so that two runs do not disturb each other
ns=$(basename "$PWD" | tr 'A-Z_./' 'a-z----' | cut -c1-50)

step=1
k() { kubectl --context "kind-$cluster" -n "$ns" "$@"; }
fail() { echo "✗ 第 $step 步：$*"; exit 1; }
pass() { echo "✓ 第 $step 步：$*"; }
# wait (up to 90 s) until a command succeeds
until_true() { n=0; until eval "$1" > /dev/null 2>&1; do sleep 1; n=$((n + 1)); [ $n -lt 90 ] || return 1; done; }
# an HTTP request from the node, which can reach pod and service addresses
get() { docker exec "$node" curl -s -m 10 "http://$1"; }
status() { docker exec "$node" curl -s -m 10 -o /dev/null -w '%{http_code}' "http://$1"; }
pods() { k get pods -l app=web -o jsonpath='{range .items[*]}{.metadata.name} {.status.podIP}{"\n"}{end}'; }
field() { k get pod "$1" -o jsonpath="{$2}"; }
# the value of one line of /info; only cpu.max has two words
value() { awk -v k="$1" '$1 == k { print (k == "cpu.max" ? $2 " " $3 : $2) }'; }

# A missing tool is not a wrong answer: say so and exit with 77, which
# tools/check_labs.sh and tools/gate.sh report as "skipped".
skip() { echo "– 跳过：$*。这是环境没备齐，不是你的代码有错（见 README 的「准备」）"; exit 77; }
tools="gcc docker"
[ "$last" -lt 2 ] || tools="gcc docker kubectl kind"
for tool in $tools; do
	command -v $tool > /dev/null || skip "没有 $tool 命令"
done
docker info > /dev/null 2>&1 || skip "连不上 docker（守护进程没在运行，或者你的用户不在 docker 组）"
if [ "$last" -ge 2 ]; then
	kind get clusters 2>/dev/null | grep -qx "$cluster" || skip "没有 kind 集群 $cluster：kind create cluster --name $cluster"
	k get nodes > /dev/null 2>&1 || skip "连不上集群 $cluster：docker start $node"
fi

gcc -static -O2 -Wall -o server user/server.c || fail "编译 server.c 失败"
grep -q '^FROM ' Dockerfile || fail "Dockerfile 里还没有 FROM 行"
img=lkd/web:$(cat server Dockerfile | sha256sum | cut -c1-12)
docker build -q -t "$img" . > build.log 2>&1 || fail "docker build 失败：$(tail -5 build.log)"
size=$(docker image inspect -f '{{.Size}}' "$img")
[ "$size" -lt 5000000 ] || fail "镜像有 $((size / 1000000)) MB：里面只应该有一个静态程序"
user=$(docker image inspect -f '{{.Config.User}}' "$img")
case $user in ''|0|0:*|root*) fail "镜像用 root 运行（User=\"$user\"）" ;; esac
pass "镜像 $((size / 1000)) KB，用户 $user"
[ "$last" -ge 2 ] || exit 0

step=2
kind load docker-image "$img" --name "$cluster" > load.log 2>&1 || fail "kind load 失败：$(tail -3 load.log)"
[ -n "$KEEP" ] || trap 'kubectl --context "kind-$cluster" delete ns "$ns" --wait=false > /dev/null 2>&1' EXIT
k delete ns "$ns" --ignore-not-found > /dev/null 2>&1
k create ns "$ns" > /dev/null || fail "建不了 namespace $ns"
sed "s|image: lkd/web:.*|image: $img|" k8s.yaml > apply.yaml
k apply -f apply.yaml > apply.log 2>&1 || fail "kubectl apply 失败：$(cat apply.log)"
k rollout status deploy/web --timeout=90s > rollout.log 2>&1 ||
	fail "Deployment web 没有就绪：$(tail -2 rollout.log) $(k get pods 2>&1)"
[ "$(pods | wc -l)" = 2 ] || fail "应该有 2 个带 app=web 的 pod，实际：$(pods)"
for p in $(pods | awk '{print $1}'); do
	ip=$(field $p .status.podIP)
	i=$(get $ip:8080/info)
	mem=$(echo "$i" | value memory.max)
	[ "$mem" = 33554432 ] || fail "$p 里的内存上限应该是 33554432（32Mi），实际：${mem:-读不到}"
	case $(echo "$i" | value cgroup) in
	v2) cpu=$(echo "$i" | value cpu.max) ;;
	*) cpu="$(echo "$i" | value cpu.cfs_quota_us) $(echo "$i" | value cpu.cfs_period_us)" ;;
	esac
	[ "$cpu" = "20000 100000" ] || fail "$p 的 CPU 配额应该是 20000/100000（200m），实际：$cpu"
	qos=$(field $p .status.qosClass)
	[ "$qos" = Burstable ] || fail "$p 的 QoS 应该是 Burstable（requests 小于 limits），实际 $qos"
	[ "$(field $p '.spec.containers[0].resources.requests.memory')" = 16Mi ] || fail "memory request 应该是 16Mi"
	[ "$(field $p '.spec.containers[0].resources.requests.cpu')" = 50m ] || fail "cpu request 应该是 50m"
done
adj=$(echo "$i" | value oom_score_adj)
pass "2 个 pod：memory.max=32Mi，CPU 20000/100000，Burstable，oom_score_adj=$adj"
[ "$last" -ge 3 ] || exit 0

step=3
vip=$(k get svc web -o jsonpath='{.spec.clusterIP}' 2>/dev/null) || fail "没有名叫 web 的 Service"
seen=
n=0
while [ $n -lt 40 ]; do
	seen="$seen $(get $vip:80/info | value hostname)"
	n=$((n + 1))
	[ "$(echo $seen | tr ' ' '\n' | sort -u | wc -l)" = 2 ] && break
done
[ "$(echo $seen | tr ' ' '\n' | sort -u | wc -l)" = 2 ] ||
	fail "经 Service $vip:80 的请求应该落到两个 pod 上，实际只看到：$(echo $seen | tr ' ' '\n' | sort -u)"
pass "Service $vip 的请求分到两个 pod"
[ "$last" -ge 4 ] || exit 0

step=4
pod=$(pods | awk 'NR == 1 {print $1}')
ip=$(field $pod .status.podIP)
ready_ips() { k get endpointslices -l kubernetes.io/service-name=web -o jsonpath='{range .items[*].endpoints[?(@.conditions.ready==true)]}{.addresses[0]}{"\n"}{end}'; }
get $ip:8080/ready/off > /dev/null
until_true "[ \$(ready_ips | grep -cx $ip) = 0 ]" || fail "$pod 说自己没就绪，可它还在 Service 的后端里（readinessProbe？）"
[ "$(field $pod '.status.containerStatuses[0].restartCount')" = 0 ] || fail "没就绪的 pod 不应该被重启（用错了探针？）"
get $ip:8080/ready/on > /dev/null
until_true "ready_ips | grep -qx $ip" || fail "$pod 重新就绪后没有回到后端里"
get $ip:8080/hang > /dev/null
until_true "[ \$(field $pod '.status.containerStatuses[0].restartCount') -ge 1 ]" ||
	fail "/healthz 一直返回 500，容器却没有被重启（livenessProbe？）"
until_true "[ \$(field $pod '.status.containerStatuses[0].ready') = true ]" || fail "重启后没有就绪"
pass "readiness 失败只是摘掉后端，liveness 失败才重启容器"
[ "$last" -ge 5 ] || exit 0

step=5
pod=$(pods | awk 'NR == 2 {print $1}')
ip=$(field $pod .status.podIP)
before=$(get $ip:8080/info | value nr_throttled)
get "$ip:8080/burn?1500" > /dev/null
after=$(get $ip:8080/info | value nr_throttled)
[ "${after:-0}" -ge $((${before:-0} + 5)) ] || fail "忙 1.5 秒，nr_throttled 只从 $before 变到 $after"
restarts=$(field $pod '.status.containerStatuses[0].restartCount')
get "$ip:8080/eat?64" > /dev/null
until_true "[ \$(field $pod '.status.containerStatuses[0].restartCount') -gt $restarts ]" || fail "吃了 64 MiB，容器没有重启"
reason=$(field $pod '.status.containerStatuses[0].lastState.terminated.reason')
[ "$reason" = OOMKilled ] || fail "重启原因应该是 OOMKilled，实际 $reason"
code=$(field $pod '.status.containerStatuses[0].lastState.terminated.exitCode')
pass "CPU 超额被节流（nr_throttled $before -> $after），内存超额被杀（OOMKilled，退出码 $code）"
