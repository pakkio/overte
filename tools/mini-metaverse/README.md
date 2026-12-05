# Overte Mini Metaverse (login server)

A small, self-contained login server for private or LAN Overte worlds. It implements the
part of the metaverse API that Interface and the domain-server use for accounts, plus a
web interface for users and administrators.

* Python 3.8+ standard library only, one file, data in SQLite (`mini-metaverse.db`).
* Passwords hashed with PBKDF2-SHA256; access/refresh/web tokens stored hashed.

## Quick start

```bash
cd tools/mini-metaverse
python3 mini_metaverse.py adduser admin --admin      # prompts for the password
python3 mini_metaverse.py serve --port 9400
```

Open `http://<server>:9400/` to log in. Admins are sent to `/admin`.

### Point Overte at it

Start **Interface** (and the **domain-server**, so it can verify users' signatures) with:

```bash
HIFI_METAVERSE_URL=http://<server>:9400 ./interface
HIFI_METAVERSE_URL=http://<server>:9400 ./domain-server
```

Then log in from Interface with an account from this server. New users can sign up from
Interface's login dialog or the web page while public sign-up is open.

## Web interface

* **Home** (`/`): log in, sign up (if open), server status, the URL to use.
* **Account** (`/account`): online status, current location, public key status, change password.
* **Admin** (`/admin`): list users with online status and location; create users; set
  passwords; make/remove admins; disable/enable; force log out; delete; open/close sign-up.

## Command line

```bash
python3 mini_metaverse.py [--db FILE] serve [--host 0.0.0.0] [--port 9400] [--base-path /server] [--public-url URL]
python3 mini_metaverse.py [--db FILE] adduser NAME [--admin] [--email E] [--password P]
python3 mini_metaverse.py [--db FILE] passwd NAME [--password P]
python3 mini_metaverse.py [--db FILE] list
```

## Implemented API

| Method | Path | Used by |
|---|---|---|
| POST | `/oauth/token` (`password`, `refresh_token` grants) | Interface login |
| POST | `/api/v1/users` | Interface sign-up |
| GET | `/api/v1/users` (auth) | People app |
| GET | `/api/v1/users/{name}/public_key` | domain-server signature check |
| GET | `/api/v1/users/{name}/location` | "go to user" |
| GET | `/api/v1/user/profile` | Interface after login |
| PUT | `/api/v1/user/public_key` | Interface key upload |
| PUT/DELETE | `/api/v1/user/location`, PUT `/api/v1/user/heartbeat` | presence |
| GET/PUT | `/api/v1/user/locker` | account settings sync |

Domains, places, groups, snapshots and friends are not implemented (empty or 404).

## Security notes

* Plain HTTP: put it behind a TLS reverse proxy (nginx, Caddy) for anything beyond a LAN,
  and use `--base-path`/`--public-url` to match the proxied URL.
* Change the admin password from `/account` after the first login if it was shared.
