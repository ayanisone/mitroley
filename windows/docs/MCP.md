# Using momolay from Claude (MCP)

momolay is a Model Context Protocol server, so Claude can see the session that is open in the app and work on it:
look at frames of the video, set scenes and spaces, generate and place sounds, mix, measure and export. It is the
Windows counterpart of the Mac's `foley-mcp`, with the same tools, arguments and results.

## How it is put together

| Piece | What it does |
| --- | --- |
| `momolay.exe` | Defines every tool (`Source/Commands`) and runs them on the open session. While it is open it listens on `127.0.0.1` only (port 47810 to 47815). |
| `momolay-mcp.exe` (beside `momolay.exe`) | A small stdio MCP server. It has no logic of its own: it asks the app for its tool list and forwards each call. This is the command you register with a client. If the app is not running it starts the `momolay.exe` next to it. |
| `%APPDATA%\momolay\control.json` | Written by the app at launch: the port and a random token. The bridge reads it; every request must carry the token (header `X-Foley-Token`, as on the Mac), which keeps web pages and other users out. |

Transport: MCP over stdio (JSON-RPC 2.0, one message per line) between the client and `momolay-mcp`; plain HTTP on
loopback between `momolay-mcp` and the app. Nothing listens on the network. Everything Claude changes goes through the
same undo stack as your own edits (Ctrl+Z).

## Set it up

**Claude Code**

```powershell
claude mcp add momolay -- "C:\Program Files\momolay\momolay-mcp.exe"
```

The Claude panel in the app (Ctrl+K) has "Copy Setup Command" with the right path filled in. For a project folder,
copy `docs/mcp.json.example` to `.mcp.json` and fix the path.

**Claude desktop app**: Settings, Developer, Edit Config, and add:

```json
{
  "mcpServers": {
    "momolay": { "command": "C:\\Program Files\\momolay\\momolay-mcp.exe" }
  }
}
```

**Any other MCP client**: register the same command as a stdio server. No arguments, no environment variables.

## What Claude can do

39 tools, the Mac's list (see `Source/Commands/Tools.cpp`). Claude should start with `get_project`, then
`analyze_video` to see the picture. Frames are sent as JPEG images.

Not yet on Windows: `import_revised_video` (the cut comparison, Conform.swift, is not ported; it answers with a
clear message). `get_revision` works on sessions made on the Mac.

## Keys and cost

Generating sound uses the ElevenLabs key saved in momolay's Settings (`%APPDATA%\momolay\keys.json`, encrypted for
this Windows user with DPAPI), so it spends that person's credits. Claude never sees the key. Without a key,
everything except generation still works, and `generate_sfx` places cues to be generated later.

## Checking it without spending anything

`momolay.exe --commandtest <session folder> <testdata folder>` runs every command against a copy of the test session
(`tools/make_testsession_timeline.py`), drives `momolay-mcp.exe` over stdio, and inspects the requests to ElevenLabs
and Anthropic without sending them.

## If it does not connect

- "momolay has not been opened on this computer yet": open the app once; it writes `control.json` at launch.
- Tools listed but calls fail: the app is closed, or no session is open.
- Two copies of the app open: the bridge talks to whichever launched last.
