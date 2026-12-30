#!/bin/bash
# 接口自测：按实验手册的场景用 curl 逐步调用接口，打印“操作、预期、实际”。
#
# 用法（在 WSL 的 lab5 目录下，先构建好镜像）：
#   docker build --network=none --pull=false --platform linux/amd64 -t lab5:local code
#   bash test/selftest.sh            # 全部场景
#   bash test/selftest.sh 1          # 只显示第 1 部分，方便分段截图（1～4）
#
# 初始化令牌和密码每次随机生成；输出中的密码、令牌都已遮蔽，可以直接截图。
# 使用独立的容器和数据卷，结束后自动删除。
set -u
IMAGE=${IMAGE:-lab5:local}
PORT=${PORT:-18080}
ONLY=${1:-all}
NAME=lab5-selftest-$$
base=http://127.0.0.1:$PORT
random() { python3 -c 'import secrets; print(secrets.token_urlsafe(32))'; }
export COURSE_BOOTSTRAP_TOKEN; COURSE_BOOTSTRAP_TOKEN=$(random)
bootstrap_token=$COURSE_BOOTSTRAP_TOKEN
wrong_token=$(random)
admin_password=$(random)
member_password=$(random)
# 令牌变量对应的身份，显示在“操作”一行。
declare -A who=([bootstrap_token]=初始化令牌 [wrong_token]=错误的令牌
  [admin_token]=管理员 [member_token]=普通账号 [old_token]=重建前的管理员令牌)
part=0
step=0 failed=0             # 全部部分
shown_steps=0 shown_failed=0 # 已显示的部分

# 显示在终端里时用颜色区分，写入文件时不带颜色。
blue='' green='' red='' off=''
if [ -t 1 ]; then blue=$'\e[34m' green=$'\e[32m' red=$'\e[31m' off=$'\e[0m'; fi

cleanup() { docker rm -f "$NAME" > /dev/null 2>&1; docker volume rm "$NAME" > /dev/null 2>&1; }
trap cleanup EXIT

say() { if [ "$ONLY" = all ] || [ "$ONLY" = "$part" ]; then echo "$@"; fi; }

section() {
  part=$1
  if [ "$ONLY" = all ]; then echo; fi
  say "━━━ $1. $2 ━━━"
}

start_container() {
  docker run -d --name "$NAME" -p "127.0.0.1:$PORT:8080" \
    --mount "source=$NAME,target=/data" -e COURSE_BOOTSTRAP_TOKEN "$IMAGE" > /dev/null || exit 1
  curl -s --retry 20 --retry-connrefused --retry-delay 1 -o /dev/null "$base/v1/ready"
}

# 遮蔽密码和令牌。
mask() {
  sed -e "s/$bootstrap_token/********/g" -e "s/$admin_password/********/g" \
      -e "s/$member_password/********/g" -e "s/$wrong_token/********/g" \
      -e 's/"accessToken":"[^"]*"/"accessToken":"********"/'
}

# 记录一步的结果，并把“一致”或“不一致”放进 $verdict。
check() {
  step=$((step + 1))
  local ok=0
  "$@" || ok=1
  failed=$((failed + ok))
  if [ "$ONLY" = all ] || [ "$ONLY" = "$part" ]; then
    shown_steps=$((shown_steps + 1)) shown_failed=$((shown_failed + ok))
  fi
  if [ $ok = 0 ]; then verdict="$green一致$off"; else verdict="$red不一致$off"; fi
}
matches() { [ "$1" = "$2" ] && [[ "$3" == *"$4"* ]]; }
all_same() { [ "$1" = "$2" ] && [ "$2" = "$3" ]; }

# call <说明> <预期状态码> <预期正文片段> <方法> <路径> [令牌变量名] [JSON 正文]
# 实际响应的正文保存在 $body 中。
call() {
  local title=$1 want=$2 fragment=$3 method=$4 path=$5 token_name=${6:-} data=${7:-}
  local args=(-s -X "$method" "$base$path") text="$method $path"
  if [ -n "$token_name" ]; then
    args+=(-H "Authorization: Bearer ${!token_name}")
    text+="  身份：${who[$token_name]}"
  fi
  if [ -n "$data" ]; then
    args+=(--json "$data")
    text+="  $data"
  fi
  local output status
  output=$(curl -w '\n%{http_code}' "${args[@]}")
  status=${output##*$'\n'}
  body=${output%$'\n'*}
  check matches "$status" "$want" "$body" "$fragment"
  say "${blue}[$step] $title${off}  $verdict"
  say "  操作  $(echo "$text" | mask)"
  say "  预期  $want  ${fragment:-（正文为空）}"
  say "  实际  $status  $(echo "${body:-（正文为空）}" | mask)"
}

# 从 $body 中取出一个字段，例如 field '["user"]'。
field() {
  printf '%s' "$body" | python3 -c "
import json, sys
value = json.load(sys.stdin)$1
print(value if isinstance(value, str) else
      json.dumps(value, ensure_ascii=False, separators=(',', ':')))"
}

start_container

section 1 '空库初始化与登录'
call '空库就绪，尚未初始化' 200 '"initialized":false' GET /v1/ready
call '令牌错误时不能初始化' 401 UNAUTHENTICATED POST /v1/bootstrap wrong_token \
  "{\"username\":\"course_admin\",\"password\":\"$admin_password\"}"
call '创建初始管理员' 201 '"role":"admin"' POST /v1/bootstrap bootstrap_token \
  "{\"username\":\"course_admin\",\"password\":\"$admin_password\"}"
created=$(field ''); admin_id=$(field '["id"]')
call '初始化完成' 200 '"initialized":true' GET /v1/ready
call '重复初始化' 409 ALREADY_INITIALIZED POST /v1/bootstrap bootstrap_token \
  "{\"username\":\"another_admin\",\"password\":\"$admin_password\"}"
call '管理员登录' 200 '"tokenType":"Bearer"' POST /v1/auth/login '' \
  "{\"username\":\"course_admin\",\"password\":\"$admin_password\"}"
admin_token=$(field '["accessToken"]'); logged=$(field '["user"]')
call '查询当前身份' 200 '"username":"course_admin"' GET /v1/me admin_token
current=$(field '')
check all_same "$created" "$logged" "$current"
say "${blue}[$step] 核对三次返回的账号信息，五个字段应逐项相同${off}  $verdict"
say "  创建  $created"
say "  登录  $logged"
say "  查询  $current"

section 2 '普通账号与权限'
call '注册普通账号' 201 '"role":"participant"' POST /v1/accounts '' \
  "{\"username\":\"lab_member\",\"password\":\"$member_password\",\"displayName\":\"小雨\"}"
member_id=$(field '["id"]')
call '再次注册相同的用户名' 409 USERNAME_TAKEN POST /v1/accounts '' \
  "{\"username\":\"lab_member\",\"password\":\"$member_password\"}"
call '注册时自带管理员角色' 422 INVALID_REQUEST POST /v1/accounts '' \
  "{\"username\":\"lab_other\",\"password\":\"$member_password\",\"role\":\"admin\"}"
call '普通账号登录' 200 '"role":"participant"' POST /v1/auth/login '' \
  "{\"username\":\"lab_member\",\"password\":\"$member_password\"}"
member_token=$(field '["accessToken"]')
call '普通账号读取账号列表' 403 FORBIDDEN GET /v1/accounts member_token
call '管理员读取账号列表' 200 '"username":"lab_member"' GET /v1/accounts admin_token
call '普通账号登出' 204 '' POST /v1/auth/logout member_token
call '登出后再用同一令牌' 401 UNAUTHENTICATED GET /v1/me member_token
call '普通账号重新登录' 200 '"role":"participant"' POST /v1/auth/login '' \
  "{\"username\":\"lab_member\",\"password\":\"$member_password\"}"
member_token=$(field '["accessToken"]')

section 3 '业务记录（票种）与权限'
call '管理员新增一条 990 分的票种' 201 '"id"' POST /v1/item admin_token '{"value":990}'
first=$(field '["id"]')
call '再新增一条 990 分' 201 '"id"' POST /v1/item admin_token '{"value":990}'
second=$(field '["id"]')
both() { echo "{\"items\":[{\"id\":\"$first\",\"value\":$1},{\"id\":\"$second\",\"value\":990}]}"; }
call '普通账号查询列表，能看到两条' 200 "$(both 990)" GET /v1/item member_token
call '普通账号改价被拒绝' 403 FORBIDDEN PATCH "/v1/item?id=$first" member_token '{"value":1200}'
call '再查第一条，仍是原价' 200 '"value":990' GET "/v1/item?id=$first" member_token
call '管理员提交相同的改价' 200 '"value":1200' PATCH "/v1/item?id=$first" admin_token '{"value":1200}'
call '再查列表，只有第一条变了' 200 "$(both 1200)" GET /v1/item member_token
call '普通账号删除被拒绝' 403 FORBIDDEN DELETE "/v1/item?id=$second" member_token
call '管理员删除第二条' 204 '' DELETE "/v1/item?id=$second" admin_token
call '再查第二条，已不存在' 404 NOT_FOUND GET "/v1/item?id=$second" admin_token
only_first="{\"items\":[{\"id\":\"$first\",\"value\":1200}]}"
call '列表中只剩第一条' 200 "$only_first" GET /v1/item member_token

section 4 '删除容器，用原数据卷重建'
docker rm -f "$NAME" > /dev/null
start_container
old_token=$admin_token
call '仍是已初始化' 200 '"initialized":true' GET /v1/ready
call '不能重复初始化' 409 ALREADY_INITIALIZED POST /v1/bootstrap bootstrap_token \
  "{\"username\":\"another_admin\",\"password\":\"$admin_password\"}"
call '令牌只保存在内存中，重建后失效' 401 UNAUTHENTICATED GET /v1/me old_token
call "原管理员登录，编号仍是 $admin_id" 200 "\"id\":\"$admin_id\"" POST /v1/auth/login '' \
  "{\"username\":\"course_admin\",\"password\":\"$admin_password\"}"
call "原普通账号登录，编号仍是 $member_id" 200 "\"id\":\"$member_id\"" POST /v1/auth/login '' \
  "{\"username\":\"lab_member\",\"password\":\"$member_password\"}"
member_token=$(field '["accessToken"]')
call '第一条仍为 1200，第二条仍已删除' 200 "$only_first" GET /v1/item member_token

echo
echo "共 $shown_steps 步，其中 $shown_failed 步与预期不一致"
[ "$failed" = 0 ]
