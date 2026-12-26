"""Client for the Zerexa Domains partner API (/api/<partner_id>/*).

Standard library only. Keep the inbound token on your server: it can
register, transfer and delete domains.
"""

from __future__ import annotations

import json
import re
import socket
import time
import urllib.error
import urllib.parse
import urllib.request
from typing import Any, Callable, Dict, Iterable, List, Mapping, Optional

VERSION = "0.0.1"
DEFAULT_BASE_URL = "https://nic.fj.kg"
ZEREXA_DNS_NAMESERVERS = ("ns1.dns.zerexa.net", "ns2.dns.zerexa.net", "ns3.dns.zerexa.net", "ns4.dns.zerexa.net")

_PARTNER_ID = re.compile(r"^[a-z0-9][a-z0-9-]{0,31}$")
_EMAIL = re.compile(r"^[^\s@]+@[^\s@]+\.[^\s@]+$")
_BUSY_CODES = frozenset({"DOMAIN_BUSY", "ACCOUNT_BUSY"})
_MAX_RETRY_DELAY = 30.0

JSON = Dict[str, Any]


class ZerexaError(Exception):
    """Base class for every error this SDK raises after sending a request."""


class ZerexaApiError(ZerexaError):
    """The server answered with an error status, or with ``success: false``."""

    def __init__(self, message: str, *, status: int, code: Optional[str] = None,
                 retry_after_seconds: Optional[float] = None, body: Optional[JSON] = None) -> None:
        super().__init__(message)
        self.message = message
        self.status = status
        self.code = code
        self.retry_after_seconds = retry_after_seconds
        self.body = body
        self.banned = isinstance(body, dict) and body.get("banned") is True

    def __repr__(self) -> str:
        return f"ZerexaApiError(status={self.status}, code={self.code!r}, message={self.message!r})"


class ZerexaNetworkError(ZerexaError):
    """No response arrived. ``timeout`` is True when the request timed out."""

    def __init__(self, message: str, *, timeout: bool = False) -> None:
        super().__init__(message)
        self.timeout = timeout


def _text(name: str, value: Any) -> str:
    if not isinstance(value, str) or not value.strip():
        raise ValueError(f"{name} is required")
    return value.strip()


def _email(name: str, value: Any) -> str:
    text = _text(name, value).lower()
    if not _EMAIL.match(text):
        raise ValueError(f"{name} is not a valid email address")
    return text


def _nameservers(value: Any) -> List[str]:
    if isinstance(value, (str, bytes)) or not isinstance(value, Iterable):
        raise ValueError("nameservers must be a list of 2 to 10 host names")
    items = list(value)
    if not 2 <= len(items) <= 10 or any(not isinstance(i, str) or not i.strip() for i in items):
        raise ValueError("nameservers must be a list of 2 to 10 host names")
    return [i.strip() for i in items]


def _optional_bool(name: str, value: Any) -> Optional[bool]:
    if value is None:
        return None
    if not isinstance(value, bool):
        raise ValueError(f"{name} must be a bool")
    return value


def _record(value: Any) -> Mapping[str, Any]:
    if not isinstance(value, Mapping):
        raise ValueError("record must be a mapping with name, type and content")
    return dict(value)


def _record_id(value: Any) -> str:
    if isinstance(value, bool) or not isinstance(value, (str, int)) or str(value).strip() == "":
        raise ValueError("id is required (use the id returned by dns.list)")
    return str(value)


class _NoRedirect(urllib.request.HTTPRedirectHandler):
    """Never follow redirects: urllib would resend the Authorization header to the new location."""

    def redirect_request(self, req, fp, code, msg, headers, newurl):  # noqa: D401
        return None


def _drop_none(data: Mapping[str, Any]) -> JSON:
    return {key: value for key, value in data.items() if value is not None}


class _Domains:
    def __init__(self, client: "ZerexaPartnerClient") -> None:
        self._c = client

    def register(self, *, email: str, subdomain: str, domain: str, nameservers: Iterable[str],
                 whois_privacy: Optional[bool] = None) -> JSON:
        """Register a Zerexa suffix domain. Safe to retry: a repeat returns alreadyRegistered."""
        body = _drop_none({
            "email": _email("email", email),
            "subdomain": _text("subdomain", subdomain),
            "domain": _text("domain", domain),
            "nameservers": _nameservers(nameservers),
            "whoisPrivacy": _optional_bool("whois_privacy", whois_privacy),
        })
        return self._c.request("POST", "register", body=body, idempotent=True)

    def list(self, *, email: str) -> JSON:
        return self._c.request("GET", "domains", query={"email": _email("email", email)})

    def get(self, *, email: str, fqdn: str) -> JSON:
        return self._c.request("GET", "domain", query={"email": _email("email", email), "fqdn": _text("fqdn", fqdn)})

    def update_nameservers(self, *, email: str, fqdn: str, nameservers: Iterable[str],
                           whois_privacy: Optional[bool] = None) -> JSON:
        body = _drop_none({
            "email": _email("email", email),
            "fqdn": _text("fqdn", fqdn),
            "nameservers": _nameservers(nameservers),
            "whoisPrivacy": _optional_bool("whois_privacy", whois_privacy),
        })
        return self._c.request("POST", "update", body=body)

    def set_whois_privacy(self, *, email: str, fqdn: str, enabled: bool) -> JSON:
        if not isinstance(enabled, bool):
            raise ValueError("enabled must be a bool")
        return self._c.request("POST", "whois-privacy", body={
            "email": _email("email", email), "fqdn": _text("fqdn", fqdn), "enabled": enabled})

    def transfer(self, *, email: str, fqdn: str, recipient_email: str) -> JSON:
        return self._c.request("POST", "transfer", body={
            "email": _email("email", email), "fqdn": _text("fqdn", fqdn),
            "recipient_email": _email("recipient_email", recipient_email)})

    def delete(self, *, email: str, fqdn: str) -> JSON:
        return self._c.request("POST", "delete", body={"email": _email("email", email), "fqdn": _text("fqdn", fqdn)})


class _Dns:
    def __init__(self, client: "ZerexaPartnerClient") -> None:
        self._c = client

    def list(self, *, email: str, fqdn: str) -> JSON:
        """Records of a domain on Zerexa DNS, or of a hosted zone (fqdn = the zone)."""
        return self._c.request("GET", "dns/records", query={"email": _email("email", email), "fqdn": _text("fqdn", fqdn)})

    def create(self, *, email: str, fqdn: str, record: Mapping[str, Any]) -> JSON:
        return self._c.request("POST", "dns/records", body={
            "email": _email("email", email), "fqdn": _text("fqdn", fqdn), "action": "create", "record": _record(record)})

    def update(self, *, email: str, fqdn: str, id: Any, record: Mapping[str, Any]) -> JSON:
        """The record name and type cannot change; delete and create instead."""
        return self._c.request("POST", "dns/records", body={
            "email": _email("email", email), "fqdn": _text("fqdn", fqdn), "action": "update",
            "id": _record_id(id), "record": _record(record)})

    def delete(self, *, email: str, fqdn: str, id: Any) -> JSON:
        return self._c.request("POST", "dns/records", body={
            "email": _email("email", email), "fqdn": _text("fqdn", fqdn), "action": "delete", "id": _record_id(id)})


class _HostedZones:
    def __init__(self, client: "ZerexaPartnerClient") -> None:
        self._c = client

    def create(self, *, email: str, domain: str) -> JSON:
        """Host any domain on Zerexa DNS. The server does not check ownership: verify it first. Safe to retry."""
        return self._c.request("POST", "hosted-zones", body={
            "email": _email("email", email), "domain": _text("domain", domain)}, idempotent=True)

    def list(self, *, email: str) -> JSON:
        return self._c.request("GET", "hosted-zones", query={"email": _email("email", email)})

    def get(self, *, email: str, domain: str) -> JSON:
        return self._c.request("GET", "hosted-zone", query={"email": _email("email", email), "domain": _text("domain", domain)})

    def transfer(self, *, email: str, domain: str, recipient_email: str) -> JSON:
        return self._c.request("POST", "hosted-zones/transfer", body={
            "email": _email("email", email), "domain": _text("domain", domain),
            "recipient_email": _email("recipient_email", recipient_email)})

    def delete(self, *, email: str, domain: str) -> JSON:
        return self._c.request("POST", "hosted-zones/delete", body={
            "email": _email("email", email), "domain": _text("domain", domain)})


class ZerexaPartnerClient:
    """Server-side client for one partner.

    Retries follow spec/CLIENT_SPEC.md: busy responses (DOMAIN_BUSY / ACCOUNT_BUSY)
    after retryAfterSeconds; network errors, timeouts, 502/504 and an uncoded 503
    only for GET requests and the idempotent register / hosted-zone create calls.
    """

    def __init__(self, *, partner_id: str, token: str, base_url: str = DEFAULT_BASE_URL,
                 timeout: float = 15.0, max_retries: int = 2, user_agent: Optional[str] = None,
                 _sleep: Callable[[float], None] = time.sleep,
                 _opener: Optional[urllib.request.OpenerDirector] = None) -> None:
        if not isinstance(partner_id, str) or not _PARTNER_ID.match(partner_id):
            raise ValueError("partner_id must be 1-32 lowercase letters, digits or hyphens, starting with a letter or digit")
        if not isinstance(token, str) or not token.strip():
            raise ValueError("token is required")
        parsed = urllib.parse.urlsplit(base_url if isinstance(base_url, str) else "")
        if parsed.scheme not in ("https", "http") or not parsed.netloc:
            raise ValueError("base_url must be an absolute https URL")
        if isinstance(timeout, bool) or not isinstance(timeout, (int, float)) or timeout <= 0:
            raise ValueError("timeout must be a positive number of seconds")
        if isinstance(max_retries, bool) or not isinstance(max_retries, int) or max_retries < 0:
            raise ValueError("max_retries must be a non-negative integer")
        self.partner_id = partner_id
        self.base_url = base_url.rstrip("/")
        self.timeout = float(timeout)
        self.max_retries = max_retries
        self.__token = token.strip()
        self._user_agent = f"zerexa-partner-sdk-python/{VERSION}" + (f" {user_agent}" if user_agent else "")
        self._sleep = _sleep
        # The API never redirects, and following one would leak the token to another host.
        self._opener = _opener or urllib.request.build_opener(_NoRedirect)
        self.domains = _Domains(self)
        self.dns = _Dns(self)
        self.hosted_zones = _HostedZones(self)

    def __repr__(self) -> str:  # never include the token
        return f"ZerexaPartnerClient(partner_id={self.partner_id!r}, base_url={self.base_url!r})"

    def quota(self, *, email: str, domain: str) -> JSON:
        """Quota pre-check. Partner registrations are unlimited except for banned accounts."""
        return self.request("GET", "quota", query={"email": _email("email", email), "domain": _text("domain", domain)})

    def request(self, method: str, path: str, *, query: Optional[Mapping[str, Any]] = None,
                body: Optional[Mapping[str, Any]] = None, idempotent: Optional[bool] = None) -> JSON:
        """Low-level call to /api/<partner_id>/<path>. Returns the decoded JSON body."""
        method = method.upper()
        if idempotent is None:
            idempotent = method == "GET"
        url = f"{self.base_url}/api/{self.partner_id}/{path}"
        if query:
            pairs = {k: ("true" if v is True else "false" if v is False else str(v))
                     for k, v in query.items() if v is not None}
            if pairs:
                url += "?" + urllib.parse.urlencode(pairs)
        headers = {
            "Accept": "application/json",
            "Authorization": f"Bearer {self.__token}",
            "User-Agent": self._user_agent,
        }
        data = None
        if body is not None:
            headers["Content-Type"] = "application/json"
            data = json.dumps(body, ensure_ascii=False).encode("utf-8")

        attempt = 0
        while True:
            req = urllib.request.Request(url, data=data, headers=headers, method=method)
            try:
                with self._opener.open(req, timeout=self.timeout) as resp:
                    status, raw, retry_header = resp.status, resp.read(), resp.headers.get("Retry-After")
            except urllib.error.HTTPError as err:
                status, raw, retry_header = err.code, err.read(), err.headers.get("Retry-After") if err.headers else None
            except (urllib.error.URLError, socket.timeout, TimeoutError, ConnectionError, OSError) as err:
                reason = getattr(err, "reason", err)
                timed_out = isinstance(reason, (socket.timeout, TimeoutError)) or "timed out" in str(reason).lower()
                network = ZerexaNetworkError(
                    f"Request timed out after {self.timeout:g} s" if timed_out else f"Request to {path} failed: {reason}",
                    timeout=timed_out)
                if idempotent and attempt < self.max_retries:
                    self._sleep(self._backoff(attempt))
                    attempt += 1
                    continue
                raise network from err

            parsed: Any = None
            if raw:
                try:
                    parsed = json.loads(raw.decode("utf-8"))
                except (ValueError, UnicodeDecodeError):
                    parsed = None
            ok = 200 <= status < 300
            if ok and isinstance(parsed, dict) and parsed.get("success") is not False:
                return parsed

            body_obj = parsed if isinstance(parsed, dict) else None
            code = body_obj.get("code") if body_obj and isinstance(body_obj.get("code"), str) else (
                "INVALID_RESPONSE" if ok else None)
            message = body_obj.get("error") if body_obj and isinstance(body_obj.get("error"), str) and body_obj.get("error") else (
                "Response was not a JSON success body" if ok else f"HTTP {status}")
            retry_after = self._retry_after(body_obj, retry_header)
            error = ZerexaApiError(message, status=status, code=code, retry_after_seconds=retry_after, body=body_obj)

            busy = code in _BUSY_CODES
            transient = idempotent and (status in (502, 504) or (status == 503 and not code))
            if (busy or transient) and attempt < self.max_retries:
                delay = min(retry_after, _MAX_RETRY_DELAY) if retry_after is not None else self._backoff(attempt)
                self._sleep(delay)
                attempt += 1
                continue
            raise error

    @staticmethod
    def _backoff(attempt: int) -> float:
        return min(0.5 * (2 ** attempt), _MAX_RETRY_DELAY)

    @staticmethod
    def _retry_after(body: Optional[JSON], header: Optional[str]) -> Optional[float]:
        for value in ((body or {}).get("retryAfterSeconds"), header):
            if value is None or isinstance(value, bool):
                continue
            try:
                number = float(value)
            except (TypeError, ValueError):
                continue
            if number >= 0:
                return number
        return None
