/*
 * Zerexa Domains partner SDK for C.
 *
 * Client for the partner API (/api/<partner_id>/...). Depends only on libcurl.
 * Keep the inbound token on your server: it can register, transfer and delete domains.
 *
 * Every API function fills *out (overwriting it: call zerexa_response_free first when
 * reusing a response) and returns out->status. On ZEREXA_OK, out->body holds the JSON
 * response for you to parse with the JSON library of your choice.
 *
 * Retries follow spec/CLIENT_SPEC.md: busy responses (DOMAIN_BUSY / ACCOUNT_BUSY) after
 * retryAfterSeconds; network errors, timeouts, 502/504 and an uncoded 503 only for GET
 * requests and the idempotent register / hosted-zone create calls.
 *
 * Threads: call zerexa_global_init() once before starting threads. A client may then be
 * used from several threads at once; each call creates its own libcurl handle.
 */
#ifndef ZEREXA_PARTNER_H
#define ZEREXA_PARTNER_H

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

#define ZEREXA_PARTNER_VERSION "0.0.1"
#define ZEREXA_DEFAULT_BASE_URL "https://nic.fj.kg"
#define ZEREXA_DNS_NS1 "ns1.dns.zerexa.net"
#define ZEREXA_DNS_NS2 "ns2.dns.zerexa.net"
#define ZEREXA_DNS_NS3 "ns3.dns.zerexa.net"
#define ZEREXA_DNS_NS4 "ns4.dns.zerexa.net"
/* Initializer for all four: const char *ns[] = ZEREXA_DNS_NAMESERVERS; (4 entries) */
#define ZEREXA_DNS_NAMESERVERS {ZEREXA_DNS_NS1, ZEREXA_DNS_NS2, ZEREXA_DNS_NS3, ZEREXA_DNS_NS4}
#define ZEREXA_DNS_NAMESERVER_COUNT 4

/* For whois_privacy arguments: leave the server default. */
#define ZEREXA_DEFAULT (-1)

typedef enum {
    ZEREXA_OK = 0,
    ZEREXA_ERR_INVALID_ARGUMENT = 1, /* nothing was sent; see message */
    ZEREXA_ERR_API = 2,              /* the server answered with an error; see http_status, code, message */
    ZEREXA_ERR_NETWORK = 3,          /* no response arrived */
    ZEREXA_ERR_TIMEOUT = 4,          /* no response within timeout_ms */
    ZEREXA_ERR_NO_MEMORY = 5
} zerexa_status;

typedef struct {
    const char *partner_id; /* required: path segment in /api/<partner_id>/ */
    const char *token;      /* required: the partner's inbound token */
    const char *base_url;   /* NULL means ZEREXA_DEFAULT_BASE_URL; may carry a path prefix */
    long timeout_ms;        /* per attempt; default 15000 */
    int max_retries;        /* default 2; 0 disables retries */
    const char *user_agent; /* optional text appended to the SDK's User-Agent */
    /* Optional replacement for the sleep between retries (seconds), e.g. for tests. */
    void (*sleep_fn)(double seconds, void *ctx);
    void *sleep_ctx;
} zerexa_options;

typedef struct {
    zerexa_status status;
    long http_status;           /* 0 when no response arrived */
    char *body;                 /* response body, NUL-terminated, or NULL */
    size_t body_len;
    char *code;                 /* server error code such as DOMAIN_NOT_FOUND, or NULL */
    char *message;              /* error message, or NULL on success */
    double retry_after_seconds; /* negative when the server gave none */
    int banned;                 /* 1 for a banned account */
} zerexa_response;

typedef struct {
    const char *name;    /* full host name, or "@" for a hosted zone apex */
    const char *type;    /* A, AAAA, CNAME, MX, TXT, SRV, CAA, NS, HTTPS, SVCB, TLSA, SSHFP, NAPTR or LOC */
    const char *content;
    int ttl;             /* 60-86400; 0 lets the server use 600 */
    int priority;        /* MX/SRV only; negative to omit */
} zerexa_dns_record;

typedef struct zerexa_client zerexa_client;

/* Call once at program start (wraps curl_global_init), and zerexa_global_cleanup at exit. */
zerexa_status zerexa_global_init(void);
void zerexa_global_cleanup(void);

/* Fills *o with the defaults; set partner_id and token afterwards. */
void zerexa_options_init(zerexa_options *o);

/* Creates a client. On failure returns a status and writes a reason into errbuf (if not NULL). */
zerexa_status zerexa_client_new(const zerexa_options *o, zerexa_client **out, char *errbuf, size_t errlen);
void zerexa_client_free(zerexa_client *c); /* wipes the token from memory */

void zerexa_response_free(zerexa_response *r); /* frees the members and resets *r */
const char *zerexa_status_string(zerexa_status s);

/* Quota pre-check. Partner registrations are unlimited except for banned accounts. */
zerexa_status zerexa_quota(zerexa_client *c, const char *email, const char *domain, zerexa_response *out);

/* Domains. nameservers: 2-10 host names; ZEREXA_DNS_NAMESERVERS (4 entries) hosts on Zerexa DNS.
 * whois_privacy: 1, 0 or ZEREXA_DEFAULT. register is safe to retry (alreadyRegistered). */
zerexa_status zerexa_domains_register(zerexa_client *c, const char *email, const char *subdomain, const char *domain,
                                      const char *const *nameservers, size_t nameserver_count, int whois_privacy,
                                      zerexa_response *out);
zerexa_status zerexa_domains_list(zerexa_client *c, const char *email, zerexa_response *out);
zerexa_status zerexa_domains_get(zerexa_client *c, const char *email, const char *fqdn, zerexa_response *out);
zerexa_status zerexa_domains_update_nameservers(zerexa_client *c, const char *email, const char *fqdn,
                                                const char *const *nameservers, size_t nameserver_count,
                                                int whois_privacy, zerexa_response *out);
zerexa_status zerexa_domains_set_whois_privacy(zerexa_client *c, const char *email, const char *fqdn, int enabled,
                                               zerexa_response *out);
zerexa_status zerexa_domains_transfer(zerexa_client *c, const char *email, const char *fqdn,
                                      const char *recipient_email, zerexa_response *out);
zerexa_status zerexa_domains_delete(zerexa_client *c, const char *email, const char *fqdn, zerexa_response *out);

/* DNS records of a domain on Zerexa DNS, or of a hosted zone (pass the zone as fqdn).
 * update cannot change the record name or type. */
zerexa_status zerexa_dns_list(zerexa_client *c, const char *email, const char *fqdn, zerexa_response *out);
zerexa_status zerexa_dns_create(zerexa_client *c, const char *email, const char *fqdn, const zerexa_dns_record *record,
                                zerexa_response *out);
zerexa_status zerexa_dns_update(zerexa_client *c, const char *email, const char *fqdn, const char *id,
                                const zerexa_dns_record *record, zerexa_response *out);
zerexa_status zerexa_dns_delete(zerexa_client *c, const char *email, const char *fqdn, const char *id,
                                zerexa_response *out);

/* Hosted zones. create does not check ownership on the server: verify it first. Safe to retry. */
zerexa_status zerexa_hosted_zones_create(zerexa_client *c, const char *email, const char *domain, zerexa_response *out);
zerexa_status zerexa_hosted_zones_list(zerexa_client *c, const char *email, zerexa_response *out);
zerexa_status zerexa_hosted_zones_get(zerexa_client *c, const char *email, const char *domain, zerexa_response *out);
zerexa_status zerexa_hosted_zones_transfer(zerexa_client *c, const char *email, const char *domain,
                                           const char *recipient_email, zerexa_response *out);
zerexa_status zerexa_hosted_zones_delete(zerexa_client *c, const char *email, const char *domain, zerexa_response *out);

/* Low-level call to /api/<partner_id>/<path> for endpoints not wrapped yet.
 * method: "GET" or "POST". query: NULL, or key, value, key, value, ..., NULL.
 * json_body: NULL or a JSON document. idempotent: 1 allows retries after network failures. */
zerexa_status zerexa_request(zerexa_client *c, const char *method, const char *path, const char *const *query,
                             const char *json_body, int idempotent, zerexa_response *out);

#ifdef __cplusplus
}
#endif

#endif /* ZEREXA_PARTNER_H */
