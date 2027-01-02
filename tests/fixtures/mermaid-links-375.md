# Mermaid links in both directions

A flowchart's link can end in an **arrow**, a **circle** or a **cross**, at one
end or at both, and `&` joins several nodes at once. See
[Mermaid's flowchart syntax](https://mermaid.js.org/syntax/flowchart.html).
*Every* chart below draws, except the [last one](#not-a-link).

## As reported

Notes sync both ways between a desktop and a NAS, and on to the cloud. The
text on each link sits on its own line.

```mermaid
graph TD
    subgraph 知识采集与前端创作层 [本地局域网桌面终端]
        A[Obsidian 编辑器网络] -->|撰写纯文本 Markdown/YAML| B(Synology Drive 同步网盘目录)
        Z[Zotero 文献管理库] -.->|API自动导出引用/摘录| A
        C[Cherry Studio 本地智能终端] -.->|MCP 协议读取/辅助生成分析| A
        B <==>|毫秒级增量双向同步| D[(Synology NAS 核心私有数据中心)]
    end

    subgraph 混合云协同与隔离灾备层 [公有与私有云边界]
        D <==>|Synology Cloud Sync 同步| E(Microsoft 365 / OneDrive 在线办公空间)
        D ==>|定期数据快照与多版本存储| F[腾讯云COS / AWS S3 冷备份]
    end

    subgraph DevOps发布与边缘加速层 [基于GitOps的无服务器计算]
        B -->|开发人员发起 Git Push| G[Gitee / GitHub 核心代码托管库]
        G -->|Webhook 钩子自动触发指令| H[腾讯云 EdgeOne / Cloudflare Pages 引擎]
        H -->|云端容器执行 NPM 构建渲染| I(生成极致优化的静态 HTML/CSS 资产)
        I -->|推送到全球 3000+ 边缘节点| J[终端用户访问: 毫秒级防篡改呈现]
    end
```

## Every link

| Link | Line | Ends |
| --- | --- | --- |
| `A <--> B` | solid | an arrow at each end |
| `A <==> B` | thick | an arrow at each end |
| `A <-.-> B` | dotted | an arrow at each end |
| `A --o B`, `A o--o B` | solid | a circle at the end, or at both |
| `A --x B`, `A x--x B` | solid | a cross at the end, or at both |
| `A ~~~ B` | none | keeps B after A and draws nothing |

```mermaid
flowchart LR
    A1[Solid] <--> A2[Both ways]
    B1[Thick] <==>|synced| B2[Both ways]
    C1[Dotted] <-. polled .-> C2[Both ways]
    D1[Circle] --o D2[One end]
    E1[Circle] o==o|thick| E2[Both ends]
    F1[Cross] --x|refused| F2[One end]
    G1[Cross] x-. dotted .-x G2[Both ends]
    H1[Hidden] ~~~ H2[No line]
    I1[Plain] --- I2[No mark]
```

## Several at once

1. Both editors save to *both* stores.
2. The report waits for the two stores.
   - It is written once.
   - It is sent to nobody.

```mermaid
flowchart TB
    Notes[Notes app] & Code[Code editor] <--> Disk[(Disk)] & Cloud[(Cloud backup)]
    Disk & Cloud --> Report>Weekly report]
    style Disk fill:#e0f2fe,stroke:#0369a1,color:#0c4a6e
```

## Text on links that spread out

> Three, then five links leave one node. No text covers another, and each
> stays on the link it belongs to.

```mermaid
flowchart TD
    Start{Which kind?} -->|a short answer| One[One]
    Start -->|something a little longer| Two[Two]
    Start -->|the last of the three| Three[Three]
```

```mermaid
flowchart TD
    Hub((Hub)) <-->|first customer| P1[North]
    Hub <-->|second customer| P2[East]
    Hub <-->|third customer| P3[South]
    Hub <-->|fourth customer| P4[West]
    Hub <-->|fifth customer| P5[Centre]
```

## Databases

The text of a database stays below its rim, on one line or on three:

```mermaid
flowchart LR
    App[App] <--> Small[(DB)]
    App <--> Large[("Orders, customers<br/>and invoices<br/>since 2019")]
    Large ==> Copy1
    subgraph Backups
        Copy1[(Copy 1)] --o Copy2[(Copy 2)]
    end
```

## Not a link

`->` is no link in Mermaid, so this chart shows its source:

```mermaid
flowchart LR
    A -> B
```

```js
// Code that only looks like links stays code
const both = (a, b) => a <-- b || a --> 0;
```
