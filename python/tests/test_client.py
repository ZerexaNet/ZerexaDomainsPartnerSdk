"""Tests against a real local HTTP server, so urllib's real request path runs."""

import json
import threading
import time
import unittest
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from urllib.parse import parse_qs, urlsplit

from zerexa_partner_sdk import (
    VERSION, ZEREXA_DNS_NAMESERVERS, ZerexaApiError, ZerexaNetworkError, ZerexaPartnerClient,
)

TOKEN = "secret-inbound-token"


class Stub:
    """Scripted responses; the last one repeats. Records every request."""

    def __init__(self):
        self.responses = []
        self.calls = []
        stub = self

        class Handler(BaseHTTPRequestHandler):
            def log_message(self, *args):
                pass

            def _handle(self):
                length = int(self.headers.get("Content-Length") or 0)
                raw = self.rfile.read(length) if length else b""
                url = urlsplit(self.path)
                stub.calls.append({
                    "method": self.command, "path": url.path,
                    "query": {k: v[0] for k, v in parse_qs(url.query).items()},
                    "headers": dict(self.headers), "body": json.loads(raw) if raw else None,
                })
                item = stub.responses.pop(0) if len(stub.responses) > 1 else stub.responses[0]
                if item.get("delay"):
                    time.sleep(item["delay"])
                status, body, headers = item["status"], item.get("body"), item.get("headers", {})
                payload = body if isinstance(body, bytes) else json.dumps(body).encode()
                self.send_response(status)
                self.send_header("Content-Type", "application/json")
                self.send_header("Content-Length", str(len(payload)))
                for k, v in headers.items():
                    self.send_header(k, v)
                self.end_headers()
                try:
                    self.wfile.write(payload)
                except (BrokenPipeError, ConnectionResetError):
                    pass  # the client gave up first (timeout test)

            do_GET = do_POST = _handle

        self.server = ThreadingHTTPServer(("127.0.0.1", 0), Handler)
        self.url = f"http://127.0.0.1:{self.server.server_address[1]}"
        threading.Thread(target=self.server.serve_forever, daemon=True).start()

    def reply(self, *items):
        self.responses = list(items)
        self.calls = []

    def close(self):
        self.server.shutdown()
        self.server.server_close()


def ok(body=None):
    return {"status": 200, "body": {"success": True, **(body or {})}}


class ClientTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.stub = Stub()

    @classmethod
    def tearDownClass(cls):
        cls.stub.close()

    def client(self, **extra):
        self.sleeps = []
        options = dict(partner_id="acme", token=TOKEN, base_url=self.stub.url, _sleep=self.sleeps.append)
        options.update(extra)
        return ZerexaPartnerClient(**options)

    def test_every_method_hits_the_documented_endpoint(self):
        e, fqdn = "u@example.com", "hello.fj.kg"
        record = {"name": "www.hello.fj.kg", "type": "A", "content": "192.0.2.9", "ttl": 600}
        cases = [
            (lambda c: c.quota(email="U@Example.com", domain="fj.kg"), "GET", "quota", {"email": e, "domain": "fj.kg"}, None),
            (lambda c: c.domains.register(email=e, subdomain="hello", domain="fj.kg", nameservers=ZEREXA_DNS_NAMESERVERS, whois_privacy=False),
             "POST", "register", {}, {"email": e, "subdomain": "hello", "domain": "fj.kg", "nameservers": list(ZEREXA_DNS_NAMESERVERS), "whoisPrivacy": False}),
            (lambda c: c.domains.list(email=e), "GET", "domains", {"email": e}, None),
            (lambda c: c.domains.get(email=e, fqdn=fqdn), "GET", "domain", {"email": e, "fqdn": fqdn}, None),
            (lambda c: c.domains.update_nameservers(email=e, fqdn=fqdn, nameservers=["a.example.net", "b.example.net"]),
             "POST", "update", {}, {"email": e, "fqdn": fqdn, "nameservers": ["a.example.net", "b.example.net"]}),
            (lambda c: c.domains.set_whois_privacy(email=e, fqdn=fqdn, enabled=False), "POST", "whois-privacy", {}, {"email": e, "fqdn": fqdn, "enabled": False}),
            (lambda c: c.domains.transfer(email=e, fqdn=fqdn, recipient_email="v@example.com"), "POST", "transfer", {}, {"email": e, "fqdn": fqdn, "recipient_email": "v@example.com"}),
            (lambda c: c.domains.delete(email=e, fqdn=fqdn), "POST", "delete", {}, {"email": e, "fqdn": fqdn}),
            (lambda c: c.dns.list(email=e, fqdn=fqdn), "GET", "dns/records", {"email": e, "fqdn": fqdn}, None),
            (lambda c: c.dns.create(email=e, fqdn=fqdn, record=record), "POST", "dns/records", {}, {"email": e, "fqdn": fqdn, "action": "create", "record": record}),
            (lambda c: c.dns.update(email=e, fqdn=fqdn, id=7, record=record), "POST", "dns/records", {}, {"email": e, "fqdn": fqdn, "action": "update", "id": "7", "record": record}),
            (lambda c: c.dns.delete(email=e, fqdn=fqdn, id="7"), "POST", "dns/records", {}, {"email": e, "fqdn": fqdn, "action": "delete", "id": "7"}),
            (lambda c: c.hosted_zones.create(email=e, domain="example.com"), "POST", "hosted-zones", {}, {"email": e, "domain": "example.com"}),
            (lambda c: c.hosted_zones.list(email=e), "GET", "hosted-zones", {"email": e}, None),
            (lambda c: c.hosted_zones.get(email=e, domain="example.com"), "GET", "hosted-zone", {"email": e, "domain": "example.com"}, None),
            (lambda c: c.hosted_zones.transfer(email=e, domain="example.com", recipient_email="v@example.com"),
             "POST", "hosted-zones/transfer", {}, {"email": e, "domain": "example.com", "recipient_email": "v@example.com"}),
            (lambda c: c.hosted_zones.delete(email=e, domain="example.com"), "POST", "hosted-zones/delete", {}, {"email": e, "domain": "example.com"}),
        ]
        for call, method, path, query, body in cases:
            with self.subTest(path=path, method=method):
                self.stub.reply(ok())
                call(self.client())
                self.assertEqual(len(self.stub.calls), 1)
                got = self.stub.calls[0]
                self.assertEqual(got["method"], method)
                self.assertEqual(got["path"], f"/api/acme/{path}")
                self.assertEqual(got["query"], query)
                self.assertEqual(got["body"], body)
                self.assertEqual(got["headers"]["Authorization"], f"Bearer {TOKEN}")
                self.assertEqual(got["headers"]["User-Agent"], f"zerexa-partner-sdk-python/{VERSION}")
                self.assertEqual(got["headers"].get("Content-Type"), None if body is None else "application/json")

    def test_api_error_carries_status_code_and_body(self):
        self.stub.reply({"status": 403, "body": {"success": False, "code": "EMAIL_MISMATCH", "error": "mismatch"}})
        with self.assertRaises(ZerexaApiError) as ctx:
            self.client().domains.get(email="u@example.com", fqdn="x.fj.kg")
        err = ctx.exception
        self.assertEqual((err.status, err.code, err.message, err.banned), (403, "EMAIL_MISMATCH", "mismatch", False))
        self.assertEqual(err.body["code"], "EMAIL_MISMATCH")

    def test_banned_and_success_false_and_non_json(self):
        self.stub.reply({"status": 403, "body": {"success": False, "banned": True, "error": "Account banned"}})
        with self.assertRaises(ZerexaApiError) as ctx:
            self.client().quota(email="u@example.com", domain="fj.kg")
        self.assertTrue(ctx.exception.banned)
        self.stub.reply({"status": 200, "body": {"success": False, "code": "X", "error": "nope"}})
        with self.assertRaises(ZerexaApiError) as ctx:
            self.client().domains.list(email="u@example.com")
        self.assertEqual((ctx.exception.status, ctx.exception.code), (200, "X"))
        self.stub.reply({"status": 400, "body": b"<html>bad</html>"})
        with self.assertRaises(ZerexaApiError) as ctx:
            self.client().domains.list(email="u@example.com")
        self.assertEqual((ctx.exception.status, ctx.exception.code, ctx.exception.body), (400, None, None))

    def test_busy_is_retried_after_retry_after_seconds(self):
        self.stub.reply({"status": 409, "body": {"success": False, "code": "DOMAIN_BUSY", "error": "busy", "retryAfterSeconds": 3}},
                        ok({"alreadyRegistered": True}))
        result = self.client().domains.register(email="u@example.com", subdomain="a", domain="fj.kg", nameservers=["a.x.net", "b.x.net"])
        self.assertTrue(result["alreadyRegistered"])
        self.assertEqual(len(self.stub.calls), 2)
        self.assertEqual(self.sleeps, [3.0])

    def test_busy_stops_after_max_retries(self):
        self.stub.reply({"status": 409, "body": {"success": False, "code": "ACCOUNT_BUSY", "error": "busy"}, "headers": {"Retry-After": "0"}})
        with self.assertRaises(ZerexaApiError) as ctx:
            self.client(max_retries=2).domains.list(email="u@example.com")
        self.assertEqual((ctx.exception.code, ctx.exception.retry_after_seconds), ("ACCOUNT_BUSY", 0.0))
        self.assertEqual(len(self.stub.calls), 3)

    def test_502_retried_for_get_but_coded_503_is_not(self):
        self.stub.reply({"status": 502, "body": {"success": False, "code": "DNS_PROVIDER_ERROR", "error": "up"}}, ok())
        self.client(max_retries=1).dns.list(email="u@example.com", fqdn="a.fj.kg")
        self.assertEqual(len(self.stub.calls), 2)
        self.assertEqual(self.sleeps, [0.5])
        self.stub.reply({"status": 503, "body": {"success": False, "code": "NOXC_NOT_CONFIGURED", "error": "off"}})
        with self.assertRaises(ZerexaApiError):
            self.client(max_retries=3).domains.list(email="u@example.com")
        self.assertEqual(len(self.stub.calls), 1)

    def test_network_failures_retry_only_idempotent_calls(self):
        dead = "http://127.0.0.1:9"  # discard port: connection refused
        client = self.client(base_url=dead, max_retries=2)
        with self.assertRaises(ZerexaNetworkError) as ctx:
            client.domains.list(email="u@example.com")
        self.assertFalse(ctx.exception.timeout)
        self.assertEqual(self.sleeps, [0.5, 1.0])
        client = self.client(base_url=dead, max_retries=2)
        with self.assertRaises(ZerexaNetworkError):
            client.domains.delete(email="u@example.com", fqdn="a.fj.kg")
        self.assertEqual(self.sleeps, [], "non-idempotent POSTs must never be resent")

    def test_timeout_is_reported(self):
        self.stub.reply({"status": 200, "body": {"success": True}, "delay": 0.5})
        with self.assertRaises(ZerexaNetworkError) as ctx:
            self.client(timeout=0.1, max_retries=0).domains.list(email="u@example.com")
        self.assertTrue(ctx.exception.timeout)

    def test_redirects_are_not_followed(self):
        self.stub.reply({"status": 302, "body": {}, "headers": {"Location": "http://127.0.0.1:9/steal"}})
        with self.assertRaises(ZerexaApiError) as ctx:
            self.client().domains.list(email="u@example.com")
        self.assertEqual(ctx.exception.status, 302)
        self.assertEqual(len(self.stub.calls), 1)

    def test_invalid_arguments_raise_before_any_request(self):
        self.stub.reply(ok())
        c = self.client()
        for call in (
            lambda: c.domains.list(email="not-an-email"),
            lambda: c.domains.register(email="u@example.com", subdomain="a", domain="fj.kg", nameservers=["one"]),
            lambda: c.domains.register(email="u@example.com", subdomain="a", domain="fj.kg", nameservers="ns1,ns2"),
            lambda: c.domains.set_whois_privacy(email="u@example.com", fqdn="a.fj.kg", enabled="yes"),
            lambda: c.dns.update(email="u@example.com", fqdn="a.fj.kg", id="", record={}),
        ):
            with self.assertRaises(ValueError):
                call()
        self.assertEqual(self.stub.calls, [])

    def test_constructor_validation(self):
        for kwargs in ({"partner_id": "Bad_ID"}, {"token": " "}, {"base_url": "ftp://x"}, {"max_retries": -1}, {"timeout": 0}):
            options = dict(partner_id="acme", token=TOKEN, base_url="https://nic.fj.kg")
            options.update(kwargs)
            with self.subTest(kwargs=kwargs), self.assertRaises(ValueError):
                ZerexaPartnerClient(**options)

    def test_token_not_in_repr_or_str(self):
        c = self.client()
        self.assertNotIn(TOKEN, repr(c))
        self.assertNotIn(TOKEN, str(c))

    def test_base_url_with_path_prefix(self):
        self.stub.reply(ok())
        self.client(base_url=self.stub.url + "/prefix/").domains.list(email="u@example.com")
        self.assertEqual(self.stub.calls[0]["path"], "/prefix/api/acme/domains")


if __name__ == "__main__":
    unittest.main()
