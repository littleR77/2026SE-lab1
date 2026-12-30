#!/usr/bin/env python3
"""公共接口的黑盒测试：启动 Docker 容器，逐条核对约定，含错误处理、并发和重建。

用法（在 lab5 目录下）：
    python3 test/contract_test.py --image lab5:local

- 每个响应都用课程给的“公共API约定.yaml”校验：状态码必须是约定列出的，
  正文必须符合对应的 schema。
- 容器的资源限制与课程的公开评测工具相同。
- 令牌和密码在运行时随机生成，不会打印出来；结束后删除测试容器和数据卷。
需要 Python 3.10+、PyYAML 和 jsonschema（Ubuntu：apt install python3-yaml python3-jsonschema）。
"""
import argparse
import http.client
import json
import os
import pathlib
import random
import re
import secrets
import socket
import subprocess
import sys
import threading
import time
from concurrent.futures import ThreadPoolExecutor

import jsonschema
import yaml

HERE = pathlib.Path(__file__).resolve().parent
SPEC = yaml.safe_load(next(HERE.parent.glob('*公共API约定*.yaml')).read_text('utf-8'))
RESOLVER = jsonschema.RefResolver('', SPEC)
SECRETS = set()      # 出现过的密码和初始化令牌，任何响应都不能包含
results = []         # (组名, 说明, 是否通过, 详情)
group_name = ''


def group(name):
    global group_name
    group_name = name
    print(f'\n== {name}', flush=True)


def check(ok, title, detail=''):
    results.append((group_name, title, bool(ok), detail))
    if ok:
        print(f'  通过  {title}')
    else:
        print(f'  失败  {title}  {detail}')
    return ok


class Reply:
    def __init__(self, status, headers, body):
        self.status, self.headers, self.raw = status, headers, body
        self.json = json.loads(body) if body else None

    @property
    def code(self):
        return self.json.get('code') if isinstance(self.json, dict) else None


def deref(node):
    return RESOLVER.resolve(node['$ref'])[1] if '$ref' in node else node


def contract_problem(method, target, reply):
    """响应与约定文件不一致时返回说明，否则返回空串。"""
    path = target.partition('?')[0]
    template = re.sub(r'^/v1/accounts/[^/]+/access$', '/v1/accounts/{accountId}/access', path)
    operation = SPEC['paths'].get(template, {}).get(method.lower())
    if operation is None:
        return ''
    responses = operation['responses']
    if str(reply.status) not in responses:
        # 413 不在约定中，但评测说明允许用它拒绝过大的正文。
        return '' if reply.status == 413 else f'约定中没有状态码 {reply.status}'
    declared = deref(responses[str(reply.status)])
    if 'content' not in declared:
        if reply.raw or 'content-length' in reply.headers or 'transfer-encoding' in reply.headers:
            return '应当没有正文'
        return ''
    if reply.headers.get('content-type') != 'application/json':
        return f'Content-Type 为 {reply.headers.get("content-type")}'
    if int(reply.headers.get('content-length', -1)) != len(reply.raw):
        return 'Content-Length 与正文长度不一致'
    schema = declared['content']['application/json']['schema']
    errors = list(jsonschema.Draft202012Validator(schema, resolver=RESOLVER).iter_errors(reply.json))
    if errors:
        return f'正文不符合 schema：{errors[0].message}'
    for name, header in declared.get('headers', {}).items():
        value = reply.headers.get(name.lower())
        if not value or header['schema'].get('const', value) != value:
            return f'响应头 {name} 为 {value!r}'
    return ''


class Client:
    def __init__(self, port):
        self.port = port

    def send(self, method, target, *, token=None, data=None, raw=None,
             media='application/json', headers=None, timeout=10):
        """data 编码为 JSON 正文；raw 原样发送。"""
        body = raw
        if data is not None:
            body = json.dumps(data, ensure_ascii=False).encode()
            if isinstance(data, dict) and isinstance(data.get('password'), str):
                SECRETS.add(data['password'])
        fields = dict(headers or {})
        if body is not None and media is not None:
            fields['Content-Type'] = media
        if token is not None:
            fields['Authorization'] = 'Bearer ' + token
        connection = http.client.HTTPConnection('127.0.0.1', self.port, timeout=timeout)
        try:
            connection.request(method, target, body, fields)
            response = connection.getresponse()
            return Reply(response.status, {k.lower(): v for k, v in response.getheaders()}, response.read())
        finally:
            connection.close()

    def expect(self, title, method, target, status, code=None, **kwargs):
        """发送请求，核对状态码、错误码、约定的格式，以及响应中没有凭据。"""
        reply = self.send(method, target, **kwargs)
        problem = contract_problem(method, target, reply)
        text = reply.raw.decode()
        if reply.status != status:
            problem = f'预期 {status}，实际 {reply.status} {text[:120]}'
        elif code and reply.code != code:
            problem = f'预期 {code}，实际 {reply.code}'
        elif any(secret in text for secret in SECRETS if len(secret) >= 8):
            problem = '响应中出现了凭据'
        check(not problem, title, problem)
        return reply


class Container:
    """与公开评测工具相同的资源限制；数据卷在重建后继续使用。"""

    def __init__(self, image):
        self.image = image
        self.name = 'lab5-contract-' + secrets.token_hex(4)
        self.token = secrets.token_urlsafe(32)
        SECRETS.add(self.token)

    def docker(self, *args, check=True):
        env = dict(os.environ, COURSE_BOOTSTRAP_TOKEN=self.token)
        return subprocess.run(['docker', *args], env=env, check=check, capture_output=True, text=True).stdout.strip()

    def start(self):
        self.docker('run', '-d', '--name', self.name, '--publish', '127.0.0.1::8080',
                    '--memory=512m', '--memory-swap=512m', '--cpus=0.75', '--pids-limit=128',
                    '--mount', f'type=volume,src={self.name},dst=/data',
                    '--env', 'COURSE_BOOTSTRAP_TOKEN', self.image)
        port = int(self.docker('port', self.name, '8080/tcp').rpartition(':')[2])
        client = Client(port)
        for _ in range(100):
            try:
                if client.send('GET', '/v1/ready').status == 200:
                    return client
            except OSError:
                pass
            time.sleep(0.05)
        raise SystemExit('服务没有就绪：' + self.docker('logs', self.name))

    def remove(self):
        self.docker('rm', '-f', self.name, check=False)

    def rebuild(self):
        self.remove()
        return self.start()

    def cleanup(self):
        self.remove()
        self.docker('volume', 'rm', self.name, check=False)


def credentials(name, password=None):
    return {'username': name, 'password': password or PASSWORD}


PASSWORD = 'Pw ' + secrets.token_urlsafe(12) + ' 🚀票 '


def test_empty(c, bootstrap):
    group('空库与初始化')
    r = c.expect('空库就绪', 'GET', '/v1/ready', 200)
    check(r.json == {'ready': True, 'contract': 'common-v1', 'project': 'events', 'initialized': False},
          '就绪响应的内容')
    c.expect('初始化前不能注册', 'POST', '/v1/accounts', 409, 'NOT_INITIALIZED', data=credentials('early_bird'))
    c.expect('初始化前没有账号可登录', 'POST', '/v1/auth/login', 401, 'INVALID_CREDENTIALS', data=credentials('early_bird'))
    c.expect('没有初始化令牌', 'POST', '/v1/bootstrap', 401, 'UNAUTHENTICATED', data=credentials('root_admin'))
    c.expect('没有令牌时不检查正文', 'POST', '/v1/bootstrap', 401, 'UNAUTHENTICATED', raw=b'{', media='text/plain')
    c.expect('初始化令牌错误', 'POST', '/v1/bootstrap', 401, 'UNAUTHENTICATED', token='x' * 43, data=credentials('root_admin'))
    c.expect('初始化令牌少一位', 'POST', '/v1/bootstrap', 401, 'UNAUTHENTICATED', token=bootstrap[:-1], data=credentials('root_admin'))
    c.expect('认证方式不是 Bearer', 'POST', '/v1/bootstrap', 401, 'UNAUTHENTICATED',
             headers={'Authorization': 'Basic ' + bootstrap}, data=credentials('root_admin'))
    c.expect('初始化正文不是 JSON', 'POST', '/v1/bootstrap', 400, 'INVALID_JSON', token=bootstrap, raw=b'{"username"')
    c.expect('初始化正文类型不对', 'POST', '/v1/bootstrap', 415, 'UNSUPPORTED_MEDIA_TYPE', token=bootstrap, raw=b'{}', media='text/plain')
    c.expect('初始化缺少密码', 'POST', '/v1/bootstrap', 422, 'INVALID_REQUEST', token=bootstrap, data={'username': 'root_admin'})
    c.expect('初始化不接受其他字段', 'POST', '/v1/bootstrap', 422, 'INVALID_REQUEST', token=bootstrap,
             data=dict(credentials('root_admin'), displayName='x'))
    check(c.send('GET', '/v1/ready').json['initialized'] is False, '以上失败都没有改变初始化状态')

    # 8 个合法请求同时初始化，恰好一个成功。
    names = [f'root_admin{i}' for i in range(8)]
    with ThreadPoolExecutor(8) as pool:
        replies = list(pool.map(lambda n: c.send('POST', '/v1/bootstrap', token=bootstrap, data=credentials(n)), names))
    winners = [r for r in replies if r.status == 201]
    check(len(winners) == 1 and all(r.code == 'ALREADY_INITIALIZED' and r.status == 409 for r in replies if r.status != 201),
          '并发初始化恰好一个成功', str([r.status for r in replies]))
    admin = winners[0].json
    check(admin['displayName'] == '课程业务管理员' and admin['role'] == 'admin' and admin['status'] == 'active',
          '初始管理员的显示名、角色和状态')
    check(c.send('GET', '/v1/ready').json['initialized'] is True, '初始化后 initialized 为 true')
    c.expect('重复初始化', 'POST', '/v1/bootstrap', 409, 'ALREADY_INITIALIZED', token=bootstrap, data=credentials('someone'))
    login = c.expect('管理员登录', 'POST', '/v1/auth/login', 200, data=credentials(admin['username'])).json
    me = c.expect('管理员查看自己', 'GET', '/v1/me', 200, token=login['accessToken']).json
    check(admin == login['user'] == me, '初始化、登录和查看自己三次返回的账号一致')
    c.expect('初始化令牌不能当登录令牌', 'GET', '/v1/me', 401, 'UNAUTHENTICATED', token=bootstrap)
    c.expect('登录令牌不能用来初始化', 'POST', '/v1/bootstrap', 401, 'UNAUTHENTICATED', token=login['accessToken'], data=credentials('someone'))
    return admin, login['accessToken']


def test_register(c):
    group('注册')
    member = c.expect('省略显示名', 'POST', '/v1/accounts', 201, data=credentials('member')).json
    check(member['displayName'] == 'member' and member['role'] == 'participant' and member['status'] == 'active',
          '默认显示名、角色和状态')
    r = c.expect('带显示名', 'POST', '/v1/accounts', 201, data=dict(credentials('named'), displayName=' "小\\雨" 🚀 ')).json
    check(r['displayName'] == ' "小\\雨" 🚀 ', '显示名原样返回')
    c.expect('重复用户名', 'POST', '/v1/accounts', 409, 'USERNAME_TAKEN', data=credentials('member', 'another password'))
    for title, name in [('3 位', 'abc'), ('32 位', 'a' * 32), ('含 _ . -', 'a_b.c-1')]:
        c.expect('用户名 ' + title, 'POST', '/v1/accounts', 201, data=credentials(name))
    for title, name in [('2 位', 'ab'), ('33 位', 'a' * 33), ('大写字母', 'Member'), ('数字开头', '1abc'), ('下划线开头', '_abc'),
                        ('含空格', 'a bc'), ('含汉字', 'abc票'), ('末尾换行', 'abc\n'), ('空串', ''), ('数字类型', 123),
                        ('null', None), ('数组', ['abc'])]:
        c.expect('用户名 ' + title, 'POST', '/v1/accounts', 422, 'INVALID_REQUEST', data=credentials('x') | {'username': name})
    for title, password in [('8 个汉字', '票' * 8), ('128 个表情', '🚀' * 128), ('含控制字符', 'a\0b\n\t\x7f12')]:
        c.expect('密码 ' + title, 'POST', '/v1/accounts', 201, data=credentials('pw' + secrets.token_hex(4), password))
    for title, password in [('7 个字符', '1234567'), ('7 个表情', '🚀' * 7), ('129 个字符', 'a' * 129), ('空串', ''), ('数字类型', 12345678),
                            ('null', None), ('布尔类型', True)]:
        c.expect('密码 ' + title, 'POST', '/v1/accounts', 422, 'INVALID_REQUEST',
                 data={'username': 'pw' + secrets.token_hex(4), 'password': password})
    for title, name in [('80 个字符', '名' * 80), ('含空格', ' a ')]:
        c.expect('显示名 ' + title, 'POST', '/v1/accounts', 201, data=dict(credentials('dn' + secrets.token_hex(4)), displayName=name))
    for title, name in [('81 个字符', '名' * 81), ('空串', ''), ('全是空格', '   '), ('含制表符', 'a\tb'), ('含 DEL', 'a\x7f'), ('null', None), ('数字类型', 1)]:
        c.expect('显示名 ' + title, 'POST', '/v1/accounts', 422, 'INVALID_REQUEST',
                 data=dict(credentials('dn' + secrets.token_hex(4)), displayName=name))
    for field, value in [('role', 'admin'), ('status', 'active'), ('id', 'U1'), ('Username', 'x'), ('', 1)]:
        c.expect(f'不接受字段 {field!r}', 'POST', '/v1/accounts', 422, 'INVALID_REQUEST', data=dict(credentials('extra_field'), **{field: value}))
    for title, raw in [('空正文', b''), ('不完整', b'{'), ('末尾多余逗号', b'{"username":"abcd","password":"12345678",}'), ('单引号', b"{'a':1}"),
                       ('NaN', b'{"username":NaN,"password":"12345678"}'), ('多个值', b'{} {}'), ('无效 UTF-8', b'{"username":"\xff","password":"12345678"}'),
                       ('重复字段', b'{"username":"abcd","username":"abcd","password":"12345678"}'),
                       ('转义后重复', b'{"username":"abcd","\\u0075sername":"abcd","password":"12345678"}')]:
        c.expect('JSON ' + title, 'POST', '/v1/accounts', 400, 'INVALID_JSON', raw=raw)
    for title, raw in [('数组', b'[]'), ('null', b'null'), ('字符串', b'"abc"'), ('单独的代理', b'{"username":"abcd","password":"1234567\\ud800"}')]:
        c.expect('JSON ' + title, 'POST', '/v1/accounts', 422, 'INVALID_REQUEST', raw=raw)
    good = json.dumps(credentials('media_ok')).encode()
    for media in ['text/plain', 'application/x-www-form-urlencoded', 'application/json; charset=gbk', 'application/xml', None]:
        c.expect(f'Content-Type {media}', 'POST', '/v1/accounts', 415, 'UNSUPPORTED_MEDIA_TYPE', raw=good, media=media)
    c.expect('Content-Type 带 charset=UTF-8', 'POST', '/v1/accounts', 201, raw=good, media='application/json; charset=UTF-8')
    return member


def test_login(c, admin_token):
    group('登录与令牌')
    first = c.expect('普通账号登录', 'POST', '/v1/auth/login', 200, data=credentials('member')).json['accessToken']
    second = c.expect('再次登录', 'POST', '/v1/auth/login', 200, data=credentials('member')).json['accessToken']
    check(first != second, '每次登录的令牌都不同')
    c.expect('密码错误', 'POST', '/v1/auth/login', 401, 'INVALID_CREDENTIALS', data=credentials('member', 'wrong password'))
    c.expect('密码少了末尾空格', 'POST', '/v1/auth/login', 401, 'INVALID_CREDENTIALS', data=credentials('member', PASSWORD.rstrip()))
    c.expect('用户名不存在', 'POST', '/v1/auth/login', 401, 'INVALID_CREDENTIALS', data=credentials('nobody_here'))
    c.expect('密码格式不合规', 'POST', '/v1/auth/login', 422, 'INVALID_REQUEST', data=credentials('member', 'short'))
    c.expect('用户名格式不合规', 'POST', '/v1/auth/login', 422, 'INVALID_REQUEST', data=credentials('A'))
    c.expect('不接受其他字段', 'POST', '/v1/auth/login', 422, 'INVALID_REQUEST', data=dict(credentials('member'), remember=True))
    c.expect('正文不是 JSON', 'POST', '/v1/auth/login', 400, 'INVALID_JSON', raw=b'username=member')
    c.expect('正文类型不对', 'POST', '/v1/auth/login', 415, 'UNSUPPORTED_MEDIA_TYPE', raw=b'{}', media='text/plain')
    for title, header in [('没有令牌', None), ('令牌无效', 'Bearer ' + 'a' * 64), ('只有 Bearer', 'Bearer'), ('Bearer 后为空', 'Bearer '),
                          ('方式不是 Bearer', 'Token ' + first), ('令牌后有多余内容', 'Bearer ' + first + 'x'), ('令牌改成大写', 'Bearer ' + first.upper())]:
        if header and header.endswith(first.upper()) and first == first.upper():
            continue
        c.expect(title, 'GET', '/v1/me', 401, 'UNAUTHENTICATED', headers={'Authorization': header} if header else None)
    c.expect('Bearer 不区分大小写', 'GET', '/v1/me', 200, headers={'Authorization': 'bearer ' + first})
    c.expect('登出', 'POST', '/v1/auth/logout', 204, token=first)
    c.expect('登出后令牌失效', 'GET', '/v1/me', 401, 'UNAUTHENTICATED', token=first)
    c.expect('重复登出', 'POST', '/v1/auth/logout', 401, 'UNAUTHENTICATED', token=first)
    c.expect('没有令牌时登出', 'POST', '/v1/auth/logout', 401, 'UNAUTHENTICATED')
    c.expect('其他会话仍有效', 'GET', '/v1/me', 200, token=second)
    return second


def test_access(c, admin, admin_token, member, member_token):
    group('账号列表与权限')
    path = f'/v1/accounts/{member["id"]}/access'
    own = f'/v1/accounts/{admin["id"]}/access'
    body = {'role': 'admin', 'status': 'active'}
    rows = c.expect('管理员读取列表', 'GET', '/v1/accounts', 200, token=admin_token).json['items']
    ids = [row['id'] for row in rows]
    check(ids == sorted(ids) and len(set(ids)) == len(ids), '按编号的 ASCII 顺序排列，没有重复')
    check(admin in rows and member in rows, '列表包含初始管理员和普通账号')
    c.expect('没有令牌', 'GET', '/v1/accounts', 401, 'UNAUTHENTICATED')
    c.expect('普通账号读取列表', 'GET', '/v1/accounts', 403, 'FORBIDDEN', token=member_token)
    c.expect('没有令牌且正文有误', 'PUT', path, 401, 'UNAUTHENTICATED', raw=b'{', media='text/plain')
    c.expect('普通账号且正文有误', 'PUT', path, 403, 'FORBIDDEN', token=member_token, raw=b'{', media='text/plain')
    c.expect('修改本人', 'PUT', own, 403, 'FORBIDDEN', token=admin_token, data=body)
    c.expect('正文不是 JSON', 'PUT', path, 400, 'INVALID_JSON', token=admin_token, raw=b'{')
    c.expect('正文类型不对', 'PUT', path, 415, 'UNSUPPORTED_MEDIA_TYPE', token=admin_token, raw=b'{}', media='text/plain')
    for title, data in [('空对象', {}), ('缺少 status', {'role': 'admin'}), ('缺少 role', {'status': 'active'}), ('不支持的角色', {'role': 'buyer', 'status': 'active'}),
                        ('角色为空串', {'role': '', 'status': 'active'}), ('角色大小写不符', {'role': 'Admin', 'status': 'active'}),
                        ('不支持的状态', {'role': 'admin', 'status': 'deleted'}), ('状态为布尔值', {'role': 'admin', 'status': True}),
                        ('多余字段', dict(body, displayName='x'))]:
        c.expect(title, 'PUT', path, 422, 'INVALID_REQUEST', token=admin_token, data=data)
    c.expect('账号不存在', 'PUT', '/v1/accounts/U99999/access', 404, 'NOT_FOUND', token=admin_token, data=body)
    c.expect('账号编号格式陌生', 'PUT', '/v1/accounts/buyer_01/access', 404, 'NOT_FOUND', token=admin_token, data=body)

    c.expect('提交相同的角色和状态', 'PUT', path, 200, token=admin_token, data={'role': member['role'], 'status': 'active'})
    c.expect('没有变化时令牌仍有效', 'GET', '/v1/me', 200, token=member_token)
    r = c.expect('授予管理员', 'PUT', path, 200, token=admin_token, data=body).json
    check(r == dict(member, role='admin'), '只有角色变化')
    c.expect('角色变化后旧令牌失效', 'GET', '/v1/me', 401, 'UNAUTHENTICATED', token=member_token)
    promoted = c.send('POST', '/v1/auth/login', data=credentials('member')).json['accessToken']
    c.expect('重新登录后有管理员权限', 'GET', '/v1/accounts', 200, token=promoted)
    c.expect('新管理员不能修改初始管理员', 'PUT', own, 403, 'FORBIDDEN', token=promoted, data={'role': 'participant', 'status': 'active'})
    c.expect('新管理员不能修改本人', 'PUT', path, 403, 'FORBIDDEN', token=promoted, data={'role': 'participant', 'status': 'active'})
    r = c.expect('停用账号', 'PUT', path, 200, token=admin_token, data={'role': 'admin', 'status': 'disabled'}).json
    check(r['status'] == 'disabled', '返回停用状态')
    c.expect('停用后令牌失效', 'GET', '/v1/accounts', 401, 'UNAUTHENTICATED', token=promoted)
    c.expect('停用后不能登录', 'POST', '/v1/auth/login', 401, 'INVALID_CREDENTIALS', data=credentials('member'))
    c.expect('停用的账号仍占用用户名', 'POST', '/v1/accounts', 409, 'USERNAME_TAKEN', data=credentials('member'))
    rows = c.send('GET', '/v1/accounts', token=admin_token).json['items']
    check(r in rows, '列表包含停用的账号')
    c.expect('重新启用并恢复角色', 'PUT', path, 200, token=admin_token, data={'role': 'participant', 'status': 'active'})
    c.expect('重新启用不恢复旧令牌', 'GET', '/v1/me', 401, 'UNAUTHENTICATED', token=promoted)
    for role in ['organizer', 'checker']:
        named = next(row for row in rows if row['username'] == 'named')
        c.expect(f'授予 {role}', 'PUT', f'/v1/accounts/{named["id"]}/access', 200, token=admin_token, data={'role': role, 'status': 'active'})
        token = c.send('POST', '/v1/auth/login', data=credentials('named')).json['accessToken']
        c.expect(f'{role} 可以查询票种', 'GET', '/v1/item', 200, token=token)
        c.expect(f'{role} 不能新增票种', 'POST', '/v1/item', 403, 'FORBIDDEN', token=token, data={'value': 1})
    return c.send('POST', '/v1/auth/login', data=credentials('member')).json['accessToken']


def test_items(c, admin_token, member_token):
    group('业务记录')
    check(c.expect('空列表', 'GET', '/v1/item', 200, token=member_token).json == {'items': []}, '空列表的内容')
    add = lambda value: c.expect(f'新增 {value} 分', 'POST', '/v1/item', 201, token=admin_token, data={'value': value}).json['id']
    listing = lambda token: {row['id']: row['value'] for row in c.send('GET', '/v1/item', token=token).json['items']}
    first, second = add(990), add(990)
    check(first != second, '金额相同的两次新增生成两条记录')
    check(listing(member_token) == {first: 990, second: 990}, '普通账号能看到两条记录')
    one, two = '/v1/item?id=' + first, '/v1/item?id=' + second
    check(c.expect('查询单条', 'GET', one, 200, token=member_token).json == {'id': first, 'value': 990}, '单条记录的内容')
    c.expect('普通账号新增', 'POST', '/v1/item', 403, 'FORBIDDEN', token=member_token, data={'value': 1})
    c.expect('普通账号新增且正文有误', 'POST', '/v1/item', 403, 'FORBIDDEN', token=member_token, raw=b'{', media='text/plain')
    c.expect('普通账号修改', 'PATCH', one, 403, 'FORBIDDEN', token=member_token, data={'value': 1200})
    c.expect('普通账号删除', 'DELETE', one, 403, 'FORBIDDEN', token=member_token)
    c.expect('普通账号修改且缺少 id', 'PATCH', '/v1/item', 403, 'FORBIDDEN', token=member_token, data={})
    check(listing(member_token) == {first: 990, second: 990}, '被拒绝的操作没有改变数据')
    for method in ['GET', 'POST', 'PATCH', 'DELETE']:
        c.expect(f'{method} 没有令牌', method, '/v1/item?id=&x=1', 401, 'UNAUTHENTICATED', raw=b'{', media='text/plain')
    check(c.expect('管理员改价', 'PATCH', one, 200, token=admin_token, data={'value': 1200}).json == {'id': first, 'value': 1200}, '改价的响应')
    check(listing(admin_token) == {first: 1200, second: 990}, '只改了指定的记录')
    c.expect('管理员删除', 'DELETE', two, 204, token=admin_token)
    c.expect('删除后查询', 'GET', two, 404, 'NOT_FOUND', token=member_token)
    c.expect('删除后修改', 'PATCH', two, 404, 'NOT_FOUND', token=admin_token, data={'value': 1})
    c.expect('重复删除', 'DELETE', two, 404, 'NOT_FOUND', token=admin_token)
    check(listing(member_token) == {first: 1200}, '列表只剩第一条')
    check(add(5) not in (first, second), '编号不复用')

    for text, value in [('0', 0), ('1000000', 1000000), ('990.0', 990), ('9.9e2', 990), ('1E6', 1000000), ('-0', 0)]:
        r = c.expect(f'value 为 {text}', 'PATCH', one, 200, token=admin_token, raw=b'{"value":%s}' % text.encode())
        check(r.json['value'] == value and '.' not in r.raw.decode(), f'{text} 按 {value} 保存')
    before = listing(admin_token)
    for text in ['null', '"990"', 'true', 'false', '9.9', '-1', '1000001', '1e7', '1e400', '[]', '{}', '[990]', '""']:
        c.expect(f'新增时 value 为 {text}', 'POST', '/v1/item', 422, 'INVALID_REQUEST', token=admin_token, raw=b'{"value":%s}' % text.encode())
        c.expect(f'修改时 value 为 {text}', 'PATCH', one, 422, 'INVALID_REQUEST', token=admin_token, raw=b'{"value":%s}' % text.encode())
    for title, raw, status, code in [('空对象', b'{}', 422, 'INVALID_REQUEST'), ('数组', b'[]', 422, 'INVALID_REQUEST'), ('字段名大小写不符', b'{"Value":1}', 422, 'INVALID_REQUEST'),
                                     ('空正文', b'', 400, 'INVALID_JSON'), ('损坏', b'{"value":}', 400, 'INVALID_JSON'), ('前导零', b'{"value":0990}', 400, 'INVALID_JSON'),
                                     ('NaN', b'{"value":NaN}', 400, 'INVALID_JSON'), ('重复字段', b'{"value":1,"value":1}', 400, 'INVALID_JSON')]:
        c.expect('新增正文 ' + title, 'POST', '/v1/item', status, code, token=admin_token, raw=raw)
        c.expect('修改正文 ' + title, 'PATCH', one, status, code, token=admin_token, raw=raw)
    c.expect('正文类型不对', 'POST', '/v1/item', 415, 'UNSUPPORTED_MEDIA_TYPE', token=admin_token, raw=b'{"value":1}', media='text/plain')
    for method in ['PATCH', 'DELETE']:
        c.expect(f'{method} 缺少 id', method, '/v1/item', 422, 'INVALID_REQUEST', token=admin_token, data={'value': 1})
    for method in ['GET', 'PATCH', 'DELETE']:
        for query in ['id=', 'id', f'id={first}&id={first}', f'id={first}&x=1', 'x=1', 'ID=' + first, 'id=a%20b', 'id=%zz', 'id=%00', 'id=' + 'a' * 65, 'id=-a']:
            c.expect(f'{method} ?{query[:24]}', method, '/v1/item?' + query, 422, 'INVALID_REQUEST', token=admin_token, data={'value': 1})
        c.expect(f'{method} 不存在的编号', method, '/v1/item?id=I404', 404, 'NOT_FOUND', token=admin_token, data={'value': 1})
    c.expect('新增时不接受查询参数', 'POST', '/v1/item?id=' + first, 422, 'INVALID_REQUEST', token=admin_token, data={'value': 1})
    check(listing(admin_token) == before, '以上失败都没有改变数据')
    return before


def test_concurrency(c, admin_token):
    group('并发')
    for i in range(5):
        with ThreadPoolExecutor(16) as pool:
            replies = list(pool.map(lambda _: c.send('POST', '/v1/accounts', data=credentials(f'rival{i}')), range(16)))
        statuses = sorted(r.status for r in replies)
        check(statuses == [201] + [409] * 15 and all(r.code == 'USERNAME_TAKEN' for r in replies if r.status == 409),
              f'第 {i + 1} 轮：16 个请求注册同一用户名，恰好一个成功', str(statuses))
    before = {row['id'] for row in c.send('GET', '/v1/item', token=admin_token).json['items']}
    with ThreadPoolExecutor(20) as pool:
        ids = list(pool.map(lambda v: c.send('POST', '/v1/item', token=admin_token, data={'value': v}).json['id'], range(100)))
    rows = {row['id']: row['value'] for row in c.send('GET', '/v1/item', token=admin_token).json['items']}
    check(len(set(ids)) == 100 and all(rows[k] == v for v, k in enumerate(ids)) and set(rows) == before | set(ids),
          '20 个线程新增 100 条，编号各不相同，列表一条不少')
    with ThreadPoolExecutor(16) as pool:
        statuses = sorted(r.status for r in pool.map(lambda _: c.send('DELETE', '/v1/item?id=' + ids[0], token=admin_token), range(16)))
    check(statuses == [204] + [404] * 15, '16 个请求删除同一条，恰好一个成功', str(statuses))
    with ThreadPoolExecutor(20) as pool:
        statuses = {r.status for r in pool.map(lambda k: c.send('DELETE', '/v1/item?id=' + k, token=admin_token), ids[1:])}
    check(statuses == {204}, '并发删除其余 99 条', str(statuses))
    tokens = []
    with ThreadPoolExecutor(20) as pool:
        tokens = list(pool.map(lambda _: c.send('POST', '/v1/auth/login', data=credentials('abc')).json['accessToken'], range(50)))
    check(len(set(tokens)) == 50 and all(c.send('GET', '/v1/me', token=t).status == 200 for t in tokens), '并发登录 50 次，令牌各不相同且都有效')


def raw_exchange(port, data, timeout=5):
    """发送原始字节，读到服务器断开为止。"""
    with socket.create_connection(('127.0.0.1', port), timeout=timeout) as s:
        try:
            s.sendall(data)
        except OSError:
            pass
        received = b''
        try:
            while chunk := s.recv(65536):
                received += chunk
        except OSError:
            pass
        return received


def test_robustness(c, admin_token):
    group('异常报文与慢速连接')
    status = lambda data: raw_exchange(c.port, data).partition(b'\r\n')[0].decode('latin-1')
    check(status(b'\x16\x03\x01\x02\x00\x01\n\n').startswith('HTTP/1.1 400'), 'TLS 握手等乱码返回 400')
    check(status(b'GET /v1/ready HTTP/1.1\r\nBad Header\r\n\r\n').startswith('HTTP/1.1 400'), '请求头格式错误返回 400')
    check(status(b'GET /' + b'a' * 20000 + b' HTTP/1.1\r\n\r\n').startswith('HTTP/1.1 414'), '地址过长返回 414')
    check(status(b'GET /v1/ready HTTP/1.1\r\nX: ' + b'a' * 20000 + b'\r\n\r\n').startswith('HTTP/1.1 431'), '请求头过长返回 431')
    body = json.dumps(credentials('chunked_user')).encode()
    chunked = b''.join(b'%x\r\n%s\r\n' % (len(body[i:i + 7]), body[i:i + 7]) for i in range(0, len(body), 7)) + b'0\r\n\r\n'
    check(status(b'POST /v1/accounts HTTP/1.1\r\nHost: x\r\nContent-Type: application/json\r\nTransfer-Encoding: chunked\r\n\r\n' + chunked)
          .startswith('HTTP/1.1 201'), '分块传输的正文')
    c.expect('未知路径', 'GET', '/v1/unknown', 404, 'NOT_FOUND')
    c.expect('末尾多余斜杠', 'GET', '/v1/item/', 404, 'NOT_FOUND', token=admin_token)
    c.expect('不支持的方法', 'DELETE', '/v1/accounts', 405, 'METHOD_NOT_ALLOWED', token=admin_token)
    padded = b' ' * 200000 + json.dumps({'value': 7}).encode()
    key = c.expect('200 KB 的合法正文', 'POST', '/v1/item', 201, token=admin_token, raw=padded).json['id']
    c.expect('删除它', 'DELETE', '/v1/item?id=' + key, 204, token=admin_token)
    c.expect('2 MB 的正文', 'POST', '/v1/item', 413, token=admin_token, raw=b' ' * 2_000_000)
    c.expect('2 MB 的正文且没有令牌', 'POST', '/v1/item', 401, 'UNAUTHENTICATED', raw=b' ' * 2_000_000)
    for title, raw, expected in [('10 万层数组', b'{"value":' + b'[' * 100000 + b']' * 100000 + b'}', 422), ('10 万层未闭合', b'[' * 100000, 400)]:
        c.expect(title, 'POST', '/v1/item', expected, token=admin_token, raw=raw)
    idle = [socket.create_connection(('127.0.0.1', c.port)) for _ in range(300)]
    for s in idle[::2]:
        s.sendall(b'POST /v1/auth/login HTTP/1.1\r\nContent-Le')
    started = time.monotonic()
    ok = c.send('GET', '/v1/ready').status == 200
    check(ok and time.monotonic() - started < 1, '300 个空闲连接不影响正常请求')
    for s in idle:
        s.close()


def test_model(c, admin_token):
    group('随机操作与模型对照')
    rng = random.Random(2027)
    model, gone, wrong = {}, [], []
    model.update({row['id']: row['value'] for row in c.send('GET', '/v1/item', token=admin_token).json['items']})
    for step in range(400):
        kind = rng.choice(['add', 'add', 'get', 'patch', 'patch', 'delete', 'list'])
        key = rng.choice(list(model) + gone[-5:] + ['T999999']) if model or gone else 'T999999'
        value = rng.choice([0, 1, 990, 1000000, 1000001, -1])
        valid = 0 <= value <= 1000000
        if kind == 'add':
            r = c.send('POST', '/v1/item', token=admin_token, data={'value': value})
            ok = r.status == (201 if valid else 422)
            if r.status == 201:
                ok = ok and r.json['id'] not in model and r.json['id'] not in gone
                model[r.json['id']] = value
        elif kind == 'patch':
            r = c.send('PATCH', '/v1/item?id=' + key, token=admin_token, data={'value': value})
            ok = r.status in ({200} if valid and key in model else {404} if valid else {422} if key in model else {404, 422})
            if r.status == 200:
                model[key] = value
        elif kind == 'delete':
            r = c.send('DELETE', '/v1/item?id=' + key, token=admin_token)
            ok = r.status == (204 if key in model else 404)
            if r.status == 204:
                del model[key]
                gone.append(key)
        elif kind == 'get':
            r = c.send('GET', '/v1/item?id=' + key, token=admin_token)
            ok = r.json == {'id': key, 'value': model[key]} if key in model else r.status == 404
        else:
            r = c.send('GET', '/v1/item', token=admin_token)
            ok = {row['id']: row['value'] for row in r.json['items']} == model
        problem = contract_problem({'add': 'POST', 'list': 'GET'}.get(kind, kind).upper(), '/v1/item', r)
        if not ok or problem:
            wrong.append((step, kind, key, value, r.status, problem))
    check(not wrong, '400 次随机的增删改查都与模型一致', str(wrong[:3]))


def test_rebuild(container, c, admin, admin_token):
    group('删除容器后重建')
    accounts = c.send('GET', '/v1/accounts', token=admin_token).json
    items = c.send('GET', '/v1/item', token=admin_token).json
    member = next(row for row in accounts['items'] if row['username'] == 'member')
    c = container.rebuild()
    check(c.expect('重建后就绪', 'GET', '/v1/ready', 200).json['initialized'] is True, '重建后仍是已初始化')
    c.expect('重建后重复初始化', 'POST', '/v1/bootstrap', 409, 'ALREADY_INITIALIZED', token=container.token, data=credentials('someone'))
    c.expect('重建前的令牌失效', 'GET', '/v1/me', 401, 'UNAUTHENTICATED', token=admin_token)
    login = c.expect('原管理员登录', 'POST', '/v1/auth/login', 200, data=credentials(admin['username'])).json
    check(login['user'] == admin, '管理员资料与重建前相同')
    admin_token = login['accessToken']
    check(c.expect('原普通账号登录', 'POST', '/v1/auth/login', 200, data=credentials('member')).json['user'] == member, '普通账号资料与重建前相同')
    check(c.send('GET', '/v1/accounts', token=admin_token).json == accounts, '账号列表与重建前相同')
    check(c.send('GET', '/v1/item', token=admin_token).json == items, '业务列表与重建前相同')
    return c, admin_token


def test_kill(container, c, admin, admin_token):
    group('写入途中强制结束容器')
    for round_number in range(3):
        known = {row['id']: row['value'] for row in c.send('GET', '/v1/item', token=admin_token).json['items']}
        confirmed, lock, stop = dict(known), threading.Lock(), threading.Event()

        def writer(worker):
            value = worker
            while not stop.is_set():
                value += 10
                try:
                    r = c.send('POST', '/v1/item', token=admin_token, data={'value': value}, timeout=3)
                except (OSError, http.client.HTTPException, ValueError):
                    return
                if r.status == 201:
                    with lock:
                        confirmed[r.json['id']] = value

        threads = [threading.Thread(target=writer, args=(i,)) for i in range(6)]
        for t in threads:
            t.start()
        time.sleep(0.6)
        container.docker('kill', '--signal=KILL', container.name)
        stop.set()
        for t in threads:
            t.join()
        c = container.rebuild()
        admin_token = c.send('POST', '/v1/auth/login', data=credentials(admin['username'])).json['accessToken']
        rows = {row['id']: row['value'] for row in c.send('GET', '/v1/item', token=admin_token).json['items']}
        missing = {k: v for k, v in confirmed.items() if rows.get(k) != v}
        check(not missing and len(confirmed) > len(known),
              f'第 {round_number + 1} 轮：已确认的 {len(confirmed) - len(known)} 次新增全部保留', str(missing)[:200])
    return c, admin_token


def test_stop(container):
    group('正常停止')
    started = time.monotonic()
    container.docker('stop', container.name)
    seconds = time.monotonic() - started
    code = container.docker('inspect', '--format', '{{.State.ExitCode}}', container.name)
    logs = container.docker('logs', container.name)
    check(seconds < 3 and code == '0', f'docker stop 用时 {seconds:.1f} 秒，退出码 {code}')
    check(not any(secret in logs for secret in SECRETS if len(secret) >= 8), '日志中没有令牌和密码')


def main():
    parser = argparse.ArgumentParser(description='公共接口的黑盒测试')
    parser.add_argument('--image', required=True, help='已经构建好的镜像，例如 lab5:local')
    args = parser.parse_args()
    container = Container(args.image)
    started = time.monotonic()
    try:
        c = container.start()
        admin, admin_token = test_empty(c, container.token)
        member = test_register(c)
        member_token = test_login(c, admin_token)
        member_token = test_access(c, admin, admin_token, member, member_token)
        test_items(c, admin_token, member_token)
        test_concurrency(c, admin_token)
        test_robustness(c, admin_token)
        test_model(c, admin_token)
        c, admin_token = test_rebuild(container, c, admin, admin_token)
        c, admin_token = test_kill(container, c, admin, admin_token)
        test_stop(container)
    finally:
        container.cleanup()
    failed = [r for r in results if not r[2]]
    print(f'\n共 {len(results)} 项检查，通过 {len(results) - len(failed)} 项，失败 {len(failed)} 项，用时 {time.monotonic() - started:.0f} 秒')
    for name, title, _, detail in failed:
        print(f'  失败：{name} / {title}  {detail}')
    return 1 if failed else 0


if __name__ == '__main__':
    sys.exit(main())
