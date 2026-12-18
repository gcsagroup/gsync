"""回环测试站和确定性的模型替身，验证客户端确实读到了末页和末段。"""
import argparse
import json
import re
import time
from collections import Counter
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from threading import Event, Lock
from urllib.parse import parse_qs, urlsplit


def numbered_text(rows):
    """每批输入单独从 1 编号，模型只能按可见 ref 引用，不能依赖上一批位置。"""
    if not rows or any(row['ref'] != n or not isinstance(row['text'], str) or not row['text'].strip()
                       for n, row in enumerate(rows, 1)):
        raise ValueError('原文缺少明确编号或正文')
    return [row['text'] for row in rows]


class Handler(BaseHTTPRequestHandler):
    counts = Counter()
    guard = Lock()
    parallel_ready = Event()

    def log_message(self, *_):
        pass

    def reply(self, status, data, mime):
        raw = data.encode()
        self.send_response(status)
        self.send_header('Content-Type', mime + '; charset=utf-8')
        self.send_header('Content-Length', str(len(raw)))
        self.end_headers()
        self.wfile.write(raw)

    def provider(self, path):
        name = path.split('/')[1]
        return name if name in ('openai', 'grok', 'gemini', 'claude', 'ollama') else None

    def authorized(self, provider):
        required = {'claude': ('x-api-key', 'fixture-provider-token'),
                    'gemini': ('x-goog-api-key', 'fixture-provider-token')}
        key, expected = required.get(provider, ('Authorization', 'Bearer fixture-provider-token'))
        others = {'x-api-key', 'x-goog-api-key', 'Authorization'} - {key}
        return self.headers.get(key) == expected and all(self.headers.get(h) is None for h in others) and (
            provider != 'claude' or self.headers.get('anthropic-version') == '2023-06-01')

    def provider_models(self, provider, params):
        if not self.authorized(provider):
            return self.reply(401, '服务商鉴权不匹配', 'text/plain')
        if 'via' in params and params['via'] != ['qa/gateway+node']:
            return self.reply(400, '分页丢失了网关参数', 'text/plain')
        case = params.get('case', [''])[0]
        if case == 'redirect':
            self.send_response(302)
            self.send_header('Location', '/redirected-model-list')
            self.end_headers()
            return
        token = 'p+/=&'
        if provider == 'ollama':
            data = {'models': [{'name': 'qa-z'}, {'name': 'qa-a'}, {'name': 'qa-z'}]}
        elif provider == 'claude':
            cursor = params.get('after_id', [''])[0]
            if cursor not in ('', token):
                return self.reply(400, 'Claude 游标编码错误', 'text/plain')
            data = {'data': [{'id': 'qa-z'}, {'id': 'qa-a' if cursor else 'qa-z'}],
                    'has_more': not cursor or case == 'repeat', 'last_id': token}
        elif provider == 'gemini':
            cursor = params.get('pageToken', [''])[0]
            if cursor not in ('', token):
                return self.reply(400, 'Gemini 游标编码错误', 'text/plain')
            models = [{'name': 'models/qa-a' if cursor else 'models/qa-z', 'supportedGenerationMethods': ['generateContent']},
                      {'name': 'models/embedding', 'supportedGenerationMethods': ['embedContent']}]
            data = {'models': models}
            if not cursor or case == 'repeat':
                data['nextPageToken'] = token
        else:
            data = {'data': [{'id': 'qa-z'}, {'id': 'qa-a'}]}
            # 界面用例同时包含常见模型与自定义别名，只有原始 ID 能发起后续对话。
            if case == 'display':
                data['data'] += [{'id': name} for name in ('gpt-6.3-astra', 'gpt-4o-mini',
                                 'claude-sonnet-4.5', 'gemini-2.5-pro', 'grok-4', 'lab/my-model:v1')]
            if case == 'long':
                data['data'].extend({'id': f'qa-{n}'} for n in range(16))
        return self.reply(200, json.dumps(data), 'application/json')

    def do_GET(self):
        target = urlsplit(self.path)
        path = target.path
        with self.guard:
            self.counts[path] += 1
            stats = dict(self.counts)
        if path == '/stats':
            return self.reply(200, json.dumps(stats), 'application/json')
        # 前四个请求互相等待，避免用总耗时猜测并发。其余请求也计入峰值，检查没有超额并发。
        if path == '/parallel':
            with self.guard:
                self.counts['active'] += 1
                self.counts['peak'] = max(self.counts['active'], self.counts['peak'])
                if self.counts['active'] >= 4:
                    self.parallel_ready.set()
            try:
                self.parallel_ready.wait(3)
                time.sleep(0.1)
            finally:
                with self.guard:
                    self.counts['active'] -= 1
            return self.reply(404, '模拟缺页', 'text/plain')
        if path == '/parallel-check':
            if stats.get('peak') != 4 or stats.get('active') != 0:
                return self.reply(409, '并发读取数量错误', 'text/plain')
            path = '/second'
        provider = self.provider(path)
        # 直连本机 Ollama 不应附带另一个服务的密钥，代理前缀则按显式配置校验。
        if path == '/api/tags':
            if any(key in self.headers for key in ('Authorization', 'x-api-key', 'x-goog-api-key')):
                return self.reply(401, '本机服务收到不应有的凭据', 'text/plain')
            names = ['qwen3:8b', 'qwen3:14b', 'gemma3:4b', 'lab/notes:latest']
            return self.reply(200, json.dumps({'models': [{'name': name} for name in names]}), 'application/json')
        if path == '/ollama/api/tags':
            return self.provider_models(provider, parse_qs(target.query))
        if provider and path == f'/{provider}/' + ('v1beta' if provider == 'gemini' else 'v1') + '/models':
            return self.provider_models(provider, parse_qs(target.query))
        if path == '/gateway/tenant/v1/models':
            if parse_qs(target.query) != {'deployment': ['test/sample'], 'revision': ['2']}:
                return self.reply(400, '网关参数不匹配', 'text/plain')
            if self.headers.get('Authorization') != 'Bearer fixture-model-list-token':
                return self.reply(401, '缺少测试服务的密钥', 'text/plain')
            return self.reply(200, json.dumps({'data': [{'id': 'qa-updated'}, {'id': 'qa-original'}, {'id': 'qa-updated'}]}), 'application/json')
        if path == '/v1/models':
            case = parse_qs(target.query).get('case', [''])[0]
            if case == 'redirect':
                self.send_response(302)
                self.send_header('Location', '/redirected-model-list')
                self.end_headers()
                return
            if case == 'unauthorized':
                return self.reply(401, '无权查看模型列表', 'text/plain')
            if case == 'malformed':
                return self.reply(200, json.dumps({'unexpected': []}), 'application/json')
            if case == 'slow':
                time.sleep(5)
            models = [] if case == 'empty' else [{'id': 'qa-original'}, {'id': 'qa-updated'}]
            try:
                return self.reply(200, json.dumps({'data': models}), 'application/json')
            except (BrokenPipeError, ConnectionResetError):
                # 慢速模型列表允许客户端在响应前取消。
                if case != 'slow':
                    raise
                return
        if path == '/redirected-model-list':
            return self.reply(200, json.dumps({'data': [{'id': 'unexpected-model'}]}), 'application/json')
        pages = {
            '/long': '<title>旅行手记</title><main><div class="article-intro">导语中提到旅行。</div>'
                     + '<p>观测员逐日记录水温与盐度，所有读数均为本次合成样本。</p>' * 110
                     + '<p>文章后半部将检验旅行叙事背后的研究问题。</p></main><a rel="next" href="/tail">下一页</a>',
            '/tail': '<article><p>潮汐末段：复核后的真正结论是潮汐驱动盐度变化，研究主题属于海洋科学。</p></article>',
            '/second': '<article><p>对照站点的观测显示，暴雨排水影响盐度超过潮汐。结论取决于站点与观测期。</p></article>',
            '/second-en': '<article><p>At the control station, storm runoff affected salinity more than tides. This finding depends on the observation site and period.</p></article>',
            '/broken': '<article><p>这是完整的第一部分，第二部分含研究结论。</p></article><a rel="next" href="/missing">下一页</a>',
            '/gate': '<title>旅行手记</title><article><p>导语已经显示，但请登录后查看全文。</p></article>',
            '/empty': '<title>太空研究进展</title><main><h1>太空研究进展</h1><div id="app"></div></main>',
        }
        return self.reply(200, pages[path], 'text/html') if path in pages else self.reply(404, '缺页', 'text/plain')

    def answer_chat(self, data, model):
        """检查对话仅带显式上下文，读取收藏前不得夹带任何保险库资料。"""
        if set(data) != {'question', 'history', 'reading'}:
            raise ValueError('意外的会话字段')
        question, history, reading = data['question'], data['history'], data['reading']
        reason = 'stop'
        # 输入框切换模型后，草稿交给新模型，旧问答与读过的收藏都不能随请求转发。
        if model == 'qa-a':
            if question != '换个模型\n继续提问' or history or reading:
                return self.reply(400, '新模型收到旧资料或草稿不完整', 'text/plain')
            text = '新模型已收到问题。'
        elif question == '给我一个阅读建议' and not history and not reading:
            # 让测试窗口能在收到答案前完成一次忙碌状态的布局与截图。
            time.sleep(0.65)
            text = '先对比两篇文章的核心结论。'
        elif question == '然后呢' and not reading and history == [
                {'role': 'user', 'text': '给我一个阅读建议'},
                {'role': 'assistant', 'text': '先对比两篇文章的核心结论。'}]:
            text = '再核对各自的依据。'
        elif question == '截断回复':
            text, reason = '不完整', 'length'
        elif question == '整理一下我的收藏' and not reading:
            text = '{"action":"select_bookmarks"}'
        elif question == '找找收藏里的天文笔记' and not reading:
            # 第二个词不在用户原话中，不能成为自动推荐的筛选条件。
            text = '{"action":"select_bookmarks","keywords":["天文笔记","旅行手记"]}'
        elif question == '对比我收藏的观测资料，盐度变化的原因有什么不同？' and len(history) == 4:
            # 同一个问题在确认前后各收到一次，首次请求不能包含本地收藏内容。
            if not reading:
                text = '{"action":"select_bookmarks","keywords":["观测资料","盐度"]}'
            elif '盐度' in reading and 'http://' not in reading:
                time.sleep(0.5)
                text = '两处站点的主要影响因素不同。\n\n第一处的盐度变化主要受潮汐驱动。对照站点受暴雨排水的影响更大，因此需要结合观测地点和时间来理解结论。'
            else:
                return self.reply(400, '所选阅读内容不符', 'text/plain')
        elif question == '能直接比较吗？' and len(history) == 6 and '盐度' in reading:
            text = '需要先核对两处站点的观测时段。'
        elif question == '演示请求边界':
            text = '{"action":"select_bookmarks","url":"https://untrusted.invalid"}'
        elif question == '再读站点对照' and '暴雨排水' in reading:
            # 上一轮含两篇，重新选择后只应携带第二篇的缓存摘要。
            text = ('{"action":"select_bookmarks","keywords":["站点对照"]}' if '文中把观测到' in reading
                    else '对照站点受暴雨排水影响更大。')
        elif question == '帮我把观测资料归档' and '暴雨排水' in reading:
            # 即使有上轮摘要也要先确认范围。若客户端试图再问一次，模型不会给出可用的分类文案。
            text = '{"action":"organize_bookmarks","keywords":["观测资料"]}'
        elif question == '按出现顺序逐条说明' and '暴雨排水' in reading:
            # 本地拼出的分类建议、目录和条目名称都不能混进后续请求。
            if any(name in json.dumps(data, ensure_ascii=False) for name in ('分类建议', '缺页资料', '收藏夹栏')):
                return self.reply(400, '泄露本地分类清单', 'text/plain')
            text = '\n'.join(f'第 {index} 条。' for index in range(1, 81))
        else:
            return self.reply(400, '对话上下文不匹配', 'text/plain')
        response = {'choices': [{'finish_reason': reason, 'message': {'content': text}}]}
        return self.reply(200, json.dumps(response), 'application/json')

    def do_POST(self):
        target = urlsplit(self.path)
        path = target.path
        provider = self.provider(path)
        if provider and not self.authorized(provider):
            return self.reply(401, '服务商鉴权不匹配', 'text/plain')
        try:
            request = json.loads(self.rfile.read(int(self.headers['Content-Length'])))
            if path in ('/api/chat', '/ollama/api/chat'):
                model, user = request['model'], request['messages'][-1]['content']
                if (request['stream'] is not False or 'response_format' in request
                        or [m['role'] for m in request['messages']] != ['system', 'user']):
                    raise ValueError('Ollama 必须请求原生、非流式的完整回复')
                if path == '/api/chat':
                    # 预设提问只能发送按钮对应的问题，草稿和收藏内容都不应随请求发送。
                    question = '帮我按主题整理收藏，建议合适的文件夹，并说明分类理由。'
                    if (model != 'qwen3:8b' or 'format' in request or 'Authorization' in self.headers
                            or json.loads(user) != {'question': question, 'history': [], 'reading': ''}):
                        raise ValueError('Ollama 普通对话请求不符合预期')
                    response = {'done': True, 'done_reason': 'stop', 'message': {
                        'role': 'assistant', 'thinking': '不展示', 'content': '{"action":"select_bookmarks"}'}}
                    return self.reply(200, json.dumps(response), 'application/json')
                if request['format']['type'] != 'object':
                    raise ValueError('Ollama 整理阶段需要原生 JSON Schema')
            elif provider == 'gemini' and path.startswith('/gemini/v1beta/models/') and path.endswith(':generateContent'):
                model = path.split('/')[-1].removesuffix(':generateContent')
                if 'model' in request or not request['systemInstruction']['parts'][0]['text'] or request['contents'][0]['role'] != 'user':
                    raise ValueError('Gemini 消息结构无效')
                if request['generationConfig']['responseMimeType'] != 'application/json':
                    raise ValueError('Gemini 未请求 JSON')
                user = request['contents'][0]['parts'][0]['text']
            elif provider == 'claude' and path == '/claude/v1/messages':
                if not request['system'] or request['max_tokens'] <= 0 or [m['role'] for m in request['messages']] != ['user']:
                    raise ValueError('Claude 消息结构无效')
                model, user = request['model'], request['messages'][0]['content']
            elif path in ('/v1/chat/completions', '/openai/v1/chat/completions', '/grok/v1/chat/completions'):
                model, user = request['model'], request['messages'][-1]['content']
                if [m['role'] for m in request['messages']] != ['system', 'user'] or not request['messages'][0]['content']:
                    raise ValueError('对话消息结构无效')
                if provider == 'openai' and model in ('qa-z', 'qa-a', 'gpt-6.3-astra') and 'response_format' not in request:
                    return self.answer_chat(json.loads(user), model)
                if provider == 'grok' and request['response_format'] != {'type': 'json_object'}:
                    raise ValueError('未请求 JSON')
                if provider == 'openai' and not model.startswith('qa-format-') and request['response_format']['type'] != 'json_schema':
                    raise ValueError('本机 OpenAI 兼容格式未启用按阶段的 JSON Schema')
            else:
                return self.reply(404, '没有此接口', 'text/plain')
            if provider and 'via' in parse_qs(target.query) and parse_qs(target.query)['via'] != ['qa/gateway+node']:
                return self.reply(400, '生成请求缺少网关参数', 'text/plain')
            if provider:
                with self.guard:
                    self.counts['post/' + provider] += 1
            if model == 'qa-redirect':
                self.send_response(307)
                self.send_header('Location', '/redirected-generation')
                self.end_headers()
                return
            if model.startswith('qa-format-'):
                option = request.get('response_format', {})
                mode = {'json_object': 'structured', 'json_schema': 'schema'}.get(option.get('type'), 'plain')
                with self.guard:
                    self.counts[f'{model}/{mode}'] += 1
                behavior = model.removeprefix('qa-format-')
                if behavior == 'object-only' and mode != 'structured':
                    return self.reply(422, '此服务只支持 JSON 对象模式', 'text/plain')
                if behavior == 'required' and mode != 'schema':
                    return self.reply(400, '缺少 JSON Schema', 'text/plain')
                if behavior in ('400', '422') and mode != 'plain':
                    return self.reply(int(behavior), '模型服务不支持 response_format', 'text/plain')
                if behavior in ('401', '403'):
                    return self.reply(int(behavior), '模型服务拒绝访问', 'text/plain')
            data = json.loads(user)
            if 'passages' in data:
                stage = 'evidence'
                passages = numbered_text(data['passages'])
                picks = [i for i, text in enumerate(passages, 1) if '潮汐末段' in text or '对照站点' in text or 'control station' in text] or [1]
                if model == 'qa-bad-pick' and data['index'] == data['total']:
                    picks.append(len(passages) + 1)
                if model == 'qa-no-pick' and data['index'] == data['total']:
                    picks.clear()
                if model == 'qa-copy-clauses':
                    daily = next((i for i, text in enumerate(passages, 1) if '观测员逐日记录' in text), None)
                    if daily is not None and daily not in picks:
                        picks.append(daily)
                if model == 'qa-repeat-points':
                    picks = [i for i, text in enumerate(passages, 1) if '观测员逐日' in text][:2] or picks
                result = {'picks': picks}
            elif 'question' in data and 'evidence' in data:
                stage = 'rewrite'
                question = data['question']
                cites = data['evidence']
                if not cites or not all(isinstance(x['source'], int) and x['text'] for x in cites):
                    raise ValueError('缺少绑定的改写依据')
                if '共同点' in question:
                    text = '这些观测都考察了哪些因素能够改变盐度。'
                    if model == 'qa-borrow-source':
                        text = '两份观测都是在海洋环境中研究盐度为什么改变。'
                    if model == 'qa-fabricate-group':
                        text = '两份材料都观察了河口或近岸水域的盐度。'
                    if model == 'qa-keyword-group':
                        text = '盐度'
                elif '差异' in question:
                    a = next(q['source'] for q in cites if '潮汐末段' in q['text'])
                    b = next(q['source'] for q in cites if '对照站点' in q['text'])
                    if model in ('qa-swap-sources', 'qa-swap-detail'):
                        a,b = b,a
                    text = (f'材料{a}把盐度起伏归因于潮汐，材料{b}则发现在其观测站点和时段内，'
                            '暴雨排水的影响比潮汐更大。')
                    if model == 'qa-unqualified':
                        text = '不论站点和时期，暴雨排水对盐度的作用始终强于潮汐。'
                else:
                    first = any('潮汐末段' in x['text'] for x in cites)
                    text = ('文中把观测到的盐度变化归因于潮汐。' if first else
                            '在给定的观测地点和时段内，暴雨排水对盐度的作用强于潮汐。')
                    if model == 'qa-persist-strength':
                        text = '潮汐是盐度变化的主要因素。'
                    if model == 'qa-bad-summary':
                        text = '观测是在河口或近岸水域完成的。'
                    if model == 'qa-copy':
                        text = cites[0]['text']
                    if model == 'qa-keyword':
                        text = '盐度'
                result = {'text': text}
            elif 'evidence' in data and 'folders' not in data:
                stage = 'common'
                cites = data['evidence']
                if len({q['source'] for q in cites}) < 2:
                    raise ValueError('共同问题需要两个来源')
                result = {'relation': 'cause', 'subject': '盐度', 'object': ''}
                if model == 'qa-wrong-relation':
                    result = {'relation': 'comparison', 'subject': '潮汐', 'object': '盐度'}
                if model in ('qa-fabricate-group', 'qa-borrow-source'):
                    result['subject'] = '近岸海域'
                if model == 'qa-keyword-group' or model == 'qa-no-common-anchor':
                    result = {'relation': 'none', 'subject': '', 'object': ''}
            elif 'evidence' in data:
                stage = 'classify'
                evidence = numbered_text(data['evidence'])
                ref = next((i for i, text in enumerate(evidence, 1) if '潮汐末段' in text or '对照站点' in text or 'control station' in text), None)
                if not ref:
                    raise ValueError('没有传递完整文章的关键证据')
                folder = next((x for x in data['folders'] if '海洋' in x['name']), {})
                new = '海洋科学' if '海洋科学' in evidence[ref - 1] else '盐度'
                first = '潮汐末段' in evidence[ref - 1]
                summary = ('文中把观测到的盐度变化归因于潮汐。' if first else
                           '在给定的观测地点和时段内，暴雨排水对盐度的作用强于潮汐。')
                result = {'summary': {'text': summary, 'refs': [ref]}, 'points': [],
                          'folderId': folder.get('id', ''), 'newFolder': '' if folder else new, 'reason': ref}
                if model in ('qa-inflate-strength', 'qa-persist-strength'):
                    result['summary']['text'] = '这次观测表明，潮汐是驱动盐度变化的主要原因。'
                if model == 'qa-repeat-points':
                    repeats = [i for i, text in enumerate(evidence, 1) if '观测员逐日' in text]
                    assert repeats
                    result['points'] = [{'text': '这组水温及盐度的逐日读数来自合成样本。', 'refs': [i]} for i in repeats + [repeats[0]]]
                if model == 'qa-duplicate':
                    result['points'] = [result['summary'].copy(), result['summary'].copy()]
                if model == 'qa-fabricate-folder':
                    result.update(folderId='', newFolder='河口或近岸水域')
                if model == 'qa-hidden-folder':
                    unrelated = next(word for word in ('旅行', '观测员', '水温')
                                     if any(word in text for text in evidence) and word not in evidence[ref - 1])
                    result.update(folderId='', newFolder=unrelated)
                if model == 'qa-wrong-folder':
                    result.update(folderId='not-a-real-folder', newFolder='')
                if model == 'qa-unrelated-existing':
                    result.update(folderId=next(x['id'] for x in data['folders'] if x['name'] == '旅行'), newFolder='')
                if model == 'qa-bad-reason':
                    result['reason'] = 0
                if model == 'qa-bad-point':
                    result['points'].append({'text': '这里有正文可以引用。', 'refs': [len(evidence) + 1]})
                if model == 'qa-bad-summary':
                    result['summary']['text'] = '观测是在河口或近岸水域完成的。'
                if model == 'qa-copy' or (model == 'qa-rewrite-copy' and not data.get('feedback')):
                    result['summary']['text'] = evidence[ref - 1].strip('。') + '！'
                if model == 'qa-copy-clauses':
                    daily = next(i for i, text in enumerate(evidence, 1) if '观测员逐日记录' in text)
                    result['points'] = [
                        {'text': '观测员逐日记录水温与盐度，复核后的真正结论是潮汐驱动盐度变化。', 'refs': [daily, ref]},
                        {'text': '观测员逐日记录水温与盐度：复核后的真正结论是潮汐驱动盐度变化。', 'refs': [daily, ref]},
                    ]
                if model == 'qa-copy-point':
                    result['points'] = [{'text': evidence[ref - 1], 'refs': [ref]}]
                if model == 'qa-keyword':
                    result['summary']['text'] = '盐度'
            elif 'items' in data:
                stage = 'group'
                items = data['items']
                if not items or [x['ref'] for x in items] != list(range(1, len(items) + 1)):
                    raise ValueError('缺少已读来源或引用编号不连续')
                owners = {}
                for item in items:
                    owners.setdefault(item['id'], item['ref'])
                refs = list(owners.values())
                theme = '这些观测都考察了哪些因素能够改变盐度。' if len(refs) > 1 else '文章讨论了潮汐对盐度的作用。'
                single = next(x for x in items if x['ref'] == refs[0])
                if len(refs) == 1 and '对照站点' in single['text']:
                    theme = '对照观测比较了潮汐与暴雨排水对盐度的作用。'
                difference = ''
                if len(owners) > 1:
                    a = next(x['source'] for x in items if '潮汐末段' in x['text'])
                    b = next(x['source'] for x in items if '对照站点' in x['text'] or 'control station' in x['text'])
                    if model in ('qa-swap-sources', 'qa-swap-detail'):
                        a, b = b, a
                    difference = (f'材料{a}把盐度起伏归因于潮汐，材料{b}则发现在其观测站点和时段内，'
                                  '暴雨排水的影响比潮汐更大。')
                if model in ('qa-fabricate-group', 'qa-loose-review') or (model == 'qa-rewrite-group' and not data.get('feedback')):
                    theme = '两份材料都观察了河口或近岸水域的盐度。'
                if model == 'qa-borrow-source' or (model == 'qa-rewrite-borrowed' and not data.get('feedback')):
                    theme = '两份观测都是在海洋环境中研究盐度为什么改变。'
                if model == 'qa-omit-limit-accepted':
                    difference = f'材料{a}把盐度起伏归因于潮汐，材料{b}则认为暴雨排水的影响比潮汐更大。'
                if model == 'qa-unqualified':
                    difference = '两份材料表明，不论站点或时段如何，暴雨排水都会比潮汐更显著地改变盐度。'
                if model == 'qa-keyword-group':
                    theme = '盐度'
                line = {'text': theme, 'refs': refs}
                contrast = {'text': difference, 'refs': refs.copy()}
                result = {'themes': [line], 'differences': [contrast] if len(owners) > 1 else []}
                if model == 'qa-duplicate' and len(owners) > 1:
                    result = {'themes': [line, line], 'differences': [contrast, contrast]}
                if model == 'qa-bad-ref':
                    result['themes'][0]['refs'].append(len(items) + 1)
                if model == 'qa-swap-detail':
                    result['differences'].append({'text': contrast['text'], 'refs': refs.copy()})
                if model == 'qa-split-difference':
                    if any(item['id'] != str(item['source']) for item in items):
                        raise ValueError('模型不需要收藏的私有编号')
                    result['differences'] = [{'text': row['text'], 'refs': [row['ref']]} for row in items]
                if model == 'qa-private-theme':
                    result['themes'].append({'text': '这份材料还考察了潮汐对盐度起伏的作用。', 'refs': [refs[0]]})
                if model == 'qa-one-owner':
                    contrast['refs'] = [x['ref'] for x in items if x['id'] == items[0]['id']]
                if model == 'qa-empty-group':
                    result = {'themes': [], 'differences': []}
            elif 'claims' in data:
                stage = 'review'
                approved = []
                for index, claim in enumerate(data['claims'], 1):
                    if claim['index'] != index or not claim['evidence']:
                        raise ValueError('结论或核验引文缺少编号')
                    text = claim['text']
                    if model != 'qa-loose-review' and any(word in text for word in ('河口', '近岸', '不论站点', '旅行')):
                        continue
                    if text.startswith('两份观测都是在海洋环境') and not any('海洋' in q['text'] for q in claim['evidence']):
                        continue
                    if model == 'qa-wrong-relation' and claim['kind'] == '研究问题':
                        continue
                    if claim['kind'] == '差异':
                        first_source = next((q['source'] for q in claim['evidence'] if '潮汐末段' in q['text']), None)
                        first_article = re.search(rf'材料{first_source}[:：]?([^材]+)', text)
                        if not first_article or '潮汐' not in first_article.group(1) or '暴雨' in first_article.group(1):
                            continue
                    approved.append(index)
                if model == 'qa-invalid-review':
                    approved.append(len(data['claims']) + 1)
                result = {'approved': approved}
            else:
                raise ValueError('未知请求阶段')
            # 模拟兼容接口的数字字符串、误用说明文字及被要求重新标注的情况。
            if model == 'qa-text-refs':
                if stage == 'evidence':
                    result['picks'] = list(map(str, result['picks']))
                elif stage == 'classify':
                    result['reason'] = [str(result['reason'])]
                    result['summary']['refs'] = list(map(str, result['summary']['refs']))
                elif stage == 'review':
                    result['approved'] = list(map(str, result['approved']))
            if model == 'qa-fix-refs' and '上次回复的编号无效' not in request['messages'][0]['content']:
                if stage == 'evidence':
                    result['picks'] = [0]
                elif stage == 'classify':
                    result['reason'] = '分类依据为第 1 段'
                elif stage == 'review':
                    result['approved'] = [False]
                elif stage == 'group':
                    result['themes'][0]['refs'] = [0]
            if model.startswith('qa-invalid-id-') and stage == 'classify':
                result['reason'] = {'text': '1abc', 'fraction': 1.5, 'multiple': [1, 2],
                                    'overflow': '18446744073709551617'}[model.removeprefix('qa-invalid-id-')]
            if model.startswith('qa-format-') and mode == 'schema':
                schema = option['json_schema']['schema']
                if not option['json_schema']['strict'] or schema.get('additionalProperties') is not False:
                    raise ValueError('未严格限定结果对象')
                if set(schema['properties']) != set(result) or set(schema['required']) != set(result):
                    raise ValueError('限定的返回字段与当前阶段不符')
                if stage == 'group':
                    row = schema['properties']['themes']['items']
                    if row['properties']['refs']['type'] != 'array' or row['properties']['refs']['items']['type'] != 'integer':
                        raise ValueError('归纳的来源类型不匹配')
            with self.guard:
                self.counts[stage] += 1
            truncated = model == 'qa-truncated' and stage == 'evidence' and data['index'] == 2
            truncation = truncated or model == 'qa-blocked'
            content = json.dumps([data] if model == 'qa-format-echo' else result, ensure_ascii=False)
            if provider == 'ollama':
                if set(request['format']['properties']) != set(result):
                    raise ValueError('Ollama 响应格式与整理阶段不匹配')
                body = {'done': model != 'qa-blocked', 'done_reason': 'length' if truncated else 'stop',
                        'message': {'role': 'assistant', 'content': content, 'thinking': '思考内容不能充当正文'}}
            elif provider == 'claude':
                body = {'stop_reason': ('refusal' if model == 'qa-blocked' else 'max_tokens') if truncation else 'end_turn',
                        'content': [{'type': 'thinking', 'thinking': '内部思考不是答案'},
                                    {'type': 'text', 'text': content}]}
            elif provider == 'gemini':
                body = {'candidates': [{'finishReason': ('SAFETY' if model == 'qa-blocked' else 'MAX_TOKENS') if truncation else 'STOP',
                                        'content': {'role': 'model', 'parts': [{'thought': True, 'text': '内部思考不是答案'},
                                                                              {'text': content}]}}]}
            else:
                body = {'choices': [{'index': 0, 'finish_reason': ('content_filter' if model == 'qa-blocked' else 'length') if truncation else 'stop',
                                     'message': {'role': 'assistant', 'content': content}}]}
            self.reply(200, json.dumps(body), 'application/json')
        except (KeyError, ValueError, TypeError, IndexError):
            self.reply(422, '测试输入缺少所需资料', 'text/plain')


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--port', type=int, default=18768)
    args = parser.parse_args()
    server = ThreadingHTTPServer(('127.0.0.1', args.port), Handler)
    print(server.server_port, flush=True)
    server.serve_forever()
