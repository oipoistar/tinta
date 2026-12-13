# Nested services

## Deployment

```mermaid
flowchart TB
  subgraph A["使用端"]
    A1["客户端 A"]
    A2["客户端 B"]
  end
  subgraph B["服务器 10.0.0.1"]
    N["nginx :443"]
    subgraph P["生产环境"]
      P1["app :8080"]
      P2[("MySQL :3306")]
      P1 --> P2
    end
    subgraph D["开发环境"]
      D1["web :18482"]
      D2["api :48482"]
      D1 --> D2
    end
  end
  subgraph C["NAS 10.0.0.2"]
    G["Gitea :3000"]
  end
  X["远程 PC"]
  A1 -->|443| N
  A2 -->|18482| D1
  N -->|8080| P1
  P1 -.取代码.-> G
  X -.隧道.-> G
```

The **production** and *development* boxes share a server. Follow
[the checks](#checks) for both incoming connections.

> The two dotted lines have different labels.

## Checks

1. Follow the client connections to the server.
2. Follow the separate routes to Gitea.

| Client | Port | Next stop |
| --- | ---: | --- |
| A | 443 | nginx |
| B | 18482 | web |

The second internal route ends at `api :48482`.
