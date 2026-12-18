# 模型连接中心与视觉标注使用说明

## 启动与入口

在启动 ImgLabel 的同一个 Python 环境中安装依赖，然后启动：

```powershell
python -m pip install -r requirements-model-connections.txt
python app.py
```

菜单“智能 → 模型连接中心”无需打开图片项目即可使用。Agent 工作台仍由 `IMGLABEL_AGENT_EXPERIMENTAL=1` 开启；工作台内也可打开连接中心。

## 接入 Strata

1. 使用现有 Strata 控制台启动模型服务，等到 API 就绪。
2. 在模型连接中心选择“导入 Strata 配置”，选择实际使用的 `strata-*.json`。这是用户主动选择文件的导入操作，Agent 不会自行扫描 Strata 的配置或读取其状态文件。
3. 导入时将 `0.0.0.0/::` 监听地址转换为客户端 `127.0.0.1`；导入模型 ID，第一枚有效 API Key 存入当前用户 Windows 凭据服务。
4. 点击“保存并快速测试”。完整测试需要勾选授权选项，再点击“保存并完整测试”。
5. 查看每项能力状态；合成图测试不能替代真实缺陷准确率验收。

连接中心不会启动、停止或更换 Strata 模型。模型加载失败、服务未启动、路径错误和 401 分别显示错误。

## 手工接入本地、内网或云端

填写连接名称、协议、部署位置、基础地址和实际模型 ID。支持手工 ID；获取模型列表失败不会阻止手工填写。基础地址可包含一个版本路径，但不填写 `/chat/completions` 等最终推理路径，不在 URL 中放 API Key。

| 协议 | 地址处理 | 凭据默认行为 |
|---|---|---|
| `openai_chat` | 基础地址自动补一个 `/v1/chat/completions` | Bearer |
| `openai_responses` | 自动补一个 `/v1/responses` | Bearer |
| `anthropic_messages` | 自动补一个 `/v1/messages` | x-api-key 和可配置 anthropic-version |
| `gemini` | 原生 models/...:generateContent，流式使用 streamGenerateContent | x-goog-api-key |
| `ollama` | 原生 `/api/chat`，模型发现使用 `/api/tags` | 有配置密钥时 Bearer |
| `custom_http` | 由声明式 path/字段映射决定 | 可选择 Bearer、自定义头或无凭据 |

只允许 loopback 地址使用 HTTP，其他地址使用 HTTPS。代理可以直连、使用系统设置或指定代理；本机默认直连。重定向不会被跟随，以免泄露凭据；应修改基础地址后重新测试。

外发策略不只信任手填的部署标签：loopback 可判为本机，RFC1918/ULA 字面 IP 可判为内网，其他地址（包括无法在此层证明属于私网的 DNS 名称）保守按外部目标处理。即使把公网地址误标为 intranet，也不能绕过外部请求许可。内网 DNS 服务仍可连接，但任务需要明确授权非本机请求；网关是否再转发到云端须由其实际部署策略确定。

“系统凭据”输入的新 Key 不写入 JSON 配置。环境变量模式填写变量名，如 `MY_MODEL_API_KEY`；程序启动后读取其当前值。环境变量修改后，已启动应用可能需要重启。没有 Windows 登录凭据会话的服务/隔离进程，应使用环境变量引用。

默认配置文件为 `%LOCALAPPDATA%\ImgLabel\model_connections.json`，保留版本、连接、角色和脱敏测试报告；项目 `config.json` 不用于存放连接密钥。

## 高级选项

高级 JSON 外层只允许 `options` 和 `limits`。例如推理模型使用 Chat 新输出 token 字段：

```json
{
  "options": {
    "structured_mode": "json_schema",
    "token_limit_field": "max_completion_tokens",
    "revision": "用户当前锁定的部署修订"
  },
  "limits": {"concurrency": 1}
}
```

`structured_mode` 可为 `json_object/json_schema/prompt`；未填写时由协议选择默认方式。json_object 和 prompt 模式会把输出 schema 作为明确指令发送，并在客户端检查返回值。json_schema 模式仍需客户端校验，不能仅凭服务接受请求断定受约束解码有效。

`token_limit_field` 仅用于 Chat，可为 `max_tokens/max_completion_tokens`。`api_version` 用于 Anthropic API 版本请求头。`revision` 在已知模型/部署修订变化时更新，使原能力报告失效。

`limits` 在阶段 A 保存并纳入配置版本；批量 RPM/TPM/并发调度在后续阶段实现。本阶段每个连接测试器按顺序发请求，不会把 limits 解释为已实施完整批量限流。

自定义 HTTP 示例：

```json
{
  "options": {
    "custom": {
      "path": "/infer",
      "model_field": "input.model",
      "messages_field": "input.messages",
      "max_tokens_field": "generation.max_tokens",
      "text_path": "result.text",
      "model_path": "result.model",
      "usage_path": "usage"
    }
  },
  "limits": {}
}
```

该适配方式使用标准消息列表；图片采用 Chat 风格 image_url/base64 内容块。只支持声明式字段映射，不执行模板代码；工具闭环和流式使用原生适配器，自定义模式会明确报告不支持。

本阶段本地 JSON Schema 校验支持 object/array/string/boolean/integer/number/null、properties、required、boolean additionalProperties、items、enum、minItems/maxItems、minimum/maximum，以及 title/description。未支持的 schema 关键字在发送前拒绝，不会静默忽略。

## 测试和角色路由

快速测试最多 2 次推理调用，检查随机文本标记和 JSON。完整测试最多 10 次，追加 schema 返回、同一非正方形图内三项随机颜色/形状/上下位置挑战、两图顺序、随机非正方形矩形定位、工具调用往返、流式和进行中客户端取消。所有视觉挑战都须正确，恒答颜色不能通过。仅使用内置合成图，不读取当前项目图像。429 可按传输策略做有上限的重试，因此 HTTP 尝试次数可能高于推理步骤计数。

状态包括通过、失败、不支持、未测试和已取消。文本通过不会自动启用视觉能力。报告记录实际模型、时间、测试版本、调用次数和服务返回的 usage；未配置价格表时费用明确显示未知。

报告有效期 7 天；修改地址、模型、协议、凭据引用或高级选项会作废旧报告。快速测试保存的是最新报告，其他未执行能力恢复为未测试；需要视觉路由时重新运行完整测试。模型别名指向的部署更新不一定能被 API 自动发现，应更新 revision 并重新测试。

在“角色分配”配置 planner/vision/coder/verifier 主连接和备用连接。规划需要文本及 JSON 通过，视觉/复核需要视觉通过。精确定位能力是单独的 grounding 结果，后续定位任务仍需校验它及实际工业数据。

角色配置不授予项目图片外发许可。当前 Agent 工作台调用非本机 planner 时，用户需勾选“允许本次规划文本发送至所选非本机连接（内网/云端）”；直接选择连接和按角色配置使用相同判断。本阶段不自动切换备用模型，也不自动从本地回退云端；路由接口只在显式允许时考虑备用和外部目标。

## 命令行诊断

测试一个已经保存的连接（配置文件中的 profile ID）：

```powershell
python scripts/verify_model_connection.py --profile-id YOUR_PROFILE_ID --output scratch/model-test.json
```

临时测试用户选定的 Strata 配置，密钥只导入内存，不写入全局设置：

```powershell
python scripts/verify_model_connection.py --strata-config 'D:\Projects\pythonProject\Strata\strata-iq2_xs.json' --full --output scratch/strata-test.json
```

云端 profile 测试额外增加 `--allow-cloud`。输出报告不包含 API Key；如果请求的任何能力未通过，进程退出码为 1，不能把“报告生成成功”理解为全部能力通过。

## 在工作台使用视觉模型标注（阶段 B）

1. 在“模型连接中心”完成所选模型的完整测试。视觉和 JSON 通过后可演练，有参考样例时还需要多图通过。生成待复核 Draft 额外要求合成图定位通过。
2. 打开图像项目，进入“智能 → 自动标注 Agent（试验）”。勾选“视觉模型”，选择已保存的连接或按 vision 角色配置，填写目标类别及外观和排除条件。若只测试模型看图定位，取消勾选其他候选工具。
3. 可各选一张项目内正例和负例。正例读取所选类别的正式标注并发送标记过的裁片。负例使用你确认的正常纹理或相似干扰。工作台会从待标注列表排除两张参考图；同内容的重复目标也会在运行时拦截。
4. 选择当前图或当前文件夹，首次先点“开始演练”。非本机连接需要单独授权本次发送真实图片及参考样例，规划文本的授权不能代替它。自然语言规划选中视觉工具时，检查任务设置后再手动开始。
5. 完成后查看请求次数、分块覆盖和候选坐标。选中一条候选可核对模型框、映射到原图的框、补看后可能得到的精修框。确认任务和模型后可勾选“生成待复核 Draft”，随后从“打开人工复核”检查。

默认分块为 1024 像素、重叠 192 像素、每图最多 12 次图像请求。大图先看总览，再扫描全部计划区块。跨内部区块边缘的候选会追加补看，定位响应无效时可在剩余预算内重查一次。请求上限包含补看和重查，视觉请求遇到限流时停止后续发送。只要覆盖有失败、未完成或预算跳过，就不能生成该图的 Draft。候选定位尚需人工复核，正式标注走原有复核流程。

## 当前交付范围

当前交付模型连接与能力测试、自然语言规划，以及真实图片的视觉定位、覆盖记录和批量待复核 Draft。多轮自主调整计划属于阶段 C，隔离生成工具属于阶段 D。

已验证 Strata 实际模型。其他协议通过本地模拟响应和消息契约测试；没有真实云端连接与凭据时，不宣称已完成对应供应商的账号实测。OAuth、云平台签名认证、外部 CLI 和 MCP 工具管理不属于阶段 A 本次实现。
