"""バックエンドのデバイスとコマンドエンコーダの相互依存を、組み直したレビュー地図で確かめる (20261203-review-device-encoder-cycle)。

流し方: python .claude/scenarios/review-map-device-encoder-cycle.py
期待: 全行 OK、終了コード 0。
1. Dx12RhiCommandEncoder から Dx12GraphicsDevice への循環に数える線 (call など) が無く、IRHIDevice を呼んでいる
2. Dx12GraphicsDevice と Dx12RhiCommandEncoder が、ほかのクラスを経由しても循環していない
3. Vulkan の 2 クラスが地図にあり、VulkanRhiCommandEncoder から VulkanGraphicsDevice への循環に数える線が無い
   (friend で private メンバーを読む ref の線は残るが、循環には数えない)
4. VulkanGraphicsDevice と VulkanRhiCommandEncoder が、ほかのクラスを経由しても循環していない
前提: Work Hub でこのリポジトリの「構造を読む」を一度流してあり、facts.json と notes.json がある。
"""
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import review_map_lib as rml  # noqa: E402

rml.ensure_venv(__file__)

import sasami_lib as lib  # noqa: E402

rep = lib.Reporter()
check = rep.report
g, _ = rml.rebuild(lib.REPO, check)
from codemap.graph import CYCLE_KINDS  # noqa: E402  (rebuild が Work Hub を sys.path に足した後に読む)

NS = "cpp:SasamiEngine::Renderer::Backends::"
DX12_DEVICE = NS + "DirectX12::Dx12GraphicsDevice"
DX12_ENCODER = NS + "DirectX12::Dx12RhiCommandEncoder"
VK_DEVICE = NS + "Vulkan::VulkanGraphicsDevice"
VK_ENCODER = NS + "Vulkan::VulkanRhiCommandEncoder"

back = [e["kind"] for e in g["edges"]
        if e["src"] == DX12_ENCODER and e["dst"] == DX12_DEVICE and e["kind"] in CYCLE_KINDS]
calls_rhi = any(e["src"] == DX12_ENCODER and e["dst"].endswith("::IRHIDevice") and e["kind"] == "call"
                for e in g["edges"])
check("1 Dx12RhiCommandEncoder -> Dx12GraphicsDevice の循環線が無く、IRHIDevice を呼んでいる",
      not back and calls_rhi, f"循環線 {back}, IRHIDevice への call {calls_rhi}")

# 指摘一覧は保存済みの注釈や ignore_findings で増減するので、循環に数える線を今のグラフでたどって判定する
adj = {}
for e in g["edges"]:
    if e["kind"] in CYCLE_KINDS:
        adj.setdefault(e["src"], set()).add(e["dst"])


def reaches(src, dst):
    seen, todo = {src}, [src]
    while todo:
        for n in adj.get(todo.pop(), ()):
            if n == dst:
                return True
            if n not in seen:
                seen.add(n)
                todo.append(n)
    return False


dx12_cycle = reaches(DX12_DEVICE, DX12_ENCODER) and reaches(DX12_ENCODER, DX12_DEVICE)
check("2 Dx12 のデバイスとエンコーダが、ほかのクラスを経由しても循環していない", not dx12_cycle,
      "エンコーダからデバイスへ戻る経路がある")

# 型が地図から消えても線が無いだけで OK にならないよう、両方のノードがあることも条件にする
nodes = {n["id"] for n in g["nodes"]}
vk_missing = [n for n in (VK_DEVICE, VK_ENCODER) if n not in nodes]
vk_back = [e["kind"] for e in g["edges"]
           if e["src"] == VK_ENCODER and e["dst"] == VK_DEVICE and e["kind"] in CYCLE_KINDS]
check("3 Vulkan のデバイスとエンコーダが地図にあり、エンコーダ -> デバイスの循環線が無い",
      not vk_missing and not vk_back, f"無いノード {vk_missing}, 循環線 {vk_back}")
vk_cycle = reaches(VK_DEVICE, VK_ENCODER) and reaches(VK_ENCODER, VK_DEVICE)
check("4 Vulkan のデバイスとエンコーダが、ほかのクラスを経由しても循環していない", not vk_cycle,
      "エンコーダからデバイスへ戻る経路がある")
sys.exit(rep.finish())
