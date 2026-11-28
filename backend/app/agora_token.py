"""Agora RTC token (AccessToken2, "007..."), a port of Agora's open-source builder
(github.com/AgoraIO/Tools, DynamicKey/AgoraDynamicKey/python3: AccessToken2.py and
RtcTokenBuilder2.py). Needed when the Agora project has an App Certificate."""
from __future__ import annotations

import base64
import hashlib
import hmac
import secrets
import struct
import time
import zlib

VERSION = "007"
SERVICE_RTC = 1
PRIV_JOIN_CHANNEL, PRIV_PUBLISH_AUDIO, PRIV_PUBLISH_VIDEO, PRIV_PUBLISH_DATA = 1, 2, 3, 4


def _u16(v: int) -> bytes:
    return struct.pack("<H", v)


def _u32(v: int) -> bytes:
    return struct.pack("<I", v)


def _str(v: bytes) -> bytes:
    return _u16(len(v)) + v


def rtc_token(app_id: str, app_certificate: str, channel: str, uid: int,
              expire_s: int = 24 * 3600) -> str:
    """Publisher token for one uid in one channel, valid for expire_s seconds."""
    issue_ts = int(time.time())
    salt = secrets.randbelow(99_999_999) + 1
    privileges = {PRIV_JOIN_CHANNEL: expire_s, PRIV_PUBLISH_AUDIO: expire_s,
                  PRIV_PUBLISH_VIDEO: expire_s, PRIV_PUBLISH_DATA: expire_s}
    service = _u16(SERVICE_RTC) + _u16(len(privileges))
    for key, value in privileges.items():
        service += _u16(key) + _u32(value)
    service += _str(channel.encode()) + _str((str(uid) if uid else "").encode())

    signing_info = (_str(app_id.encode()) + _u32(issue_ts) + _u32(expire_s) + _u32(salt)
                    + _u16(1) + service)
    signing = hmac.new(_u32(issue_ts), app_certificate.encode(), hashlib.sha256).digest()
    signing = hmac.new(_u32(salt), signing, hashlib.sha256).digest()
    signature = hmac.new(signing, signing_info, hashlib.sha256).digest()
    return VERSION + base64.b64encode(zlib.compress(_str(signature) + signing_info)).decode()
