# mitroley relay

Lets people work on one mitroley session from different networks. Each Mac connects out to this program and it passes
their messages along. It cannot read them: they are locked on the Macs with a secret that is never sent here.

## Run it

Needs Python 3.8 or newer and nothing else.

```bash
python3 relay.py
```

It listens on port 8787. For another port: `PORT=9000 python3 relay.py`. Open that port in the server's firewall.

In mitroley, open Work Together and put the server's address under Relay server, for example `203.0.113.5:8787`.
Then share: the session gets an invite to copy and send.

## Keep it running (systemd)

```ini
[Unit]
Description=mitroley relay
After=network.target

[Service]
ExecStart=/usr/bin/python3 /opt/mitroley-relay/relay.py
Environment=PORT=8787
Restart=always
User=nobody

[Install]
WantedBy=multi-user.target
```

## A wss:// address

The relay speaks plain WebSocket. To give it a secure address, put it behind nginx or Caddy on a domain with a
certificate and pass WebSocket traffic to `127.0.0.1:8787`. In mitroley the relay is then `wss://relay.your-domain`.
With Caddy:

```
relay.your-domain {
    reverse_proxy 127.0.0.1:8787
}
```

## Limits

300 sessions at once, 12 people joining each, 2 MB a message, and a connection silent for 90 seconds is dropped.
They are constants at the top of `relay.py`.
