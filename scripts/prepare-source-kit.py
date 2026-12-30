#!/usr/bin/env python3
"""按构建输入白名单生成内部源码候选，并校验锁定版本、依赖声明及归档正文。"""
import hashlib
import json
import os
import subprocess
import tempfile
import zipfile
from importlib import metadata
from pathlib import Path

from source_kit_inputs import source_files, verify_archive

ROOT = Path(__file__).resolve().parents[1]
OUT = ROOT/'build/distribution'
OUT.mkdir(parents=True,exist_ok=True)
inputs = {}
inventory = []


def include(name, data):
    """仓库输入和生成文件共用一个命名空间，任何重名都必须在写入归档前报告。"""
    if name in inputs:
        raise ValueError('归档路径重复：'+name)
    inputs[name] = data


for file in source_files(ROOT):
    include(file.relative_to(ROOT).as_posix(), file.read_bytes())

pin, = json.loads((ROOT/'Package.resolved').read_text())['pins']
checkout = ROOT/'build/swift/checkouts/ZIPFoundation'
if subprocess.check_output(['git','-C',checkout,'rev-parse','HEAD'],text=True).strip()!=pin['state']['revision']:
    raise ValueError('Swift 依赖检出与锁文件不一致')
notice = 'distribution/licenses/ZIPFoundation-MIT.txt'
if inputs[notice] != (checkout/'LICENSE').read_bytes():
    raise ValueError('ZIPFoundation 授权文本与锁定依赖不一致')
inventory.append({'package':'ZIPFoundation',**pin['state'],'license':'MIT','files':[notice],'scope':'主包及扩展'})
inventory.append({'package':'Gumbo','version':'0.14.1','license':'Apache-2.0','files':['distribution/licenses/Gumbo-Apache-2.0.txt'],'scope':'网页正文解析'})
runtime = (ROOT/'tools/connectors/requirements-lock.txt').read_text().splitlines()
packaging = [line for line in (ROOT/'tools/connectors/requirements-build.txt').read_text().splitlines() if not line.startswith('-r ')]
for line in runtime + packaging:
    name,version = line.split('==')
    dependency = metadata.distribution(name)
    if dependency.version != version:
        raise ValueError('依赖版本与锁文件不符：'+name)
    notices = []
    for path in dependency.files or ():
        if '.dist-info/' not in str(path) or not any(word in str(path).lower() for word in ('license','copying','notice')):
            continue
        target = 'distribution/python-notices/'+name+'/'+str(path)
        include(target,dependency.locate_file(path).read_bytes())
        notices.append(target)
    if not notices:
        raise ValueError('依赖缺少许可文本：'+name)
    inventory.append({'package':name,'version':version,'license':dependency.metadata.get('License-Expression') or dependency.metadata.get('License'),
                      'files':notices,'scope':'连接器及测试依赖' if line in runtime else '打包工具'})
include('distribution/dependencies.json',(json.dumps(inventory,ensure_ascii=False,indent=2)+'\n').encode())
include('README.md',inputs['distribution/BUILD.md'])
manifest = {name:hashlib.sha256(data).hexdigest() for name,data in sorted(inputs.items())}
include('distribution/manifest.json',json.dumps(manifest,indent=2).encode())
dest = OUT/'PBsync-source-candidate.zip'
with tempfile.TemporaryDirectory(dir=OUT) as temp:
    pending = Path(temp)/'candidate.zip'
    with zipfile.ZipFile(pending,'w',zipfile.ZIP_DEFLATED) as archive:
        for name,data in sorted(inputs.items()):
            archive.writestr(name,data)
    with zipfile.ZipFile(pending) as archive:
        verify_archive(archive, inputs)
    os.replace(pending,dest)
(OUT/'dependencies.json').write_bytes(inputs['distribution/dependencies.json'])
print(f'已回读 {len(inputs)} 个文件、{len(inventory)} 个锁定依赖。{dest}')
