<?php

declare(strict_types=1);

namespace Zerexa\PartnerSdk;

/**
 * Server-side client for the Zerexa Domains partner API (/api/<partnerId>/*).
 *
 * Keep the inbound token on your server: it can register, transfer and delete domains.
 *
 * Retries follow spec/CLIENT_SPEC.md: busy responses (DOMAIN_BUSY / ACCOUNT_BUSY) after
 * retryAfterSeconds; network errors, timeouts, 502/504 and an uncoded 503 only for GET
 * requests and the idempotent register / hosted-zone create calls.
 */
final class Client
{
    public const VERSION = '0.0.1';
    public const DEFAULT_BASE_URL = 'https://nic.fj.kg';
    /** Use these nameservers to host a domain on Zerexa DNS. */
    public const ZEREXA_DNS_NAMESERVERS = ['ns1.dns.zerexa.net', 'ns2.dns.zerexa.net', 'ns3.dns.zerexa.net', 'ns4.dns.zerexa.net'];

    private const BUSY_CODES = ['DOMAIN_BUSY', 'ACCOUNT_BUSY'];
    private const MAX_RETRY_DELAY = 30.0;

    public readonly Domains $domains;
    public readonly Dns $dns;
    public readonly HostedZones $hostedZones;
    public readonly string $partnerId;
    public readonly string $baseUrl;

    private readonly string $token;
    private readonly string $userAgent;
    private readonly string $transport;
    /** @var \Closure(float): void */
    private readonly \Closure $sleep;

    /**
     * @param string      $transport 'curl', 'stream' or null to use curl when the extension is loaded.
     * @param \Closure|null $sleep   Replaces usleep between retries (for tests).
     */
    public function __construct(
        string $partnerId,
        string $token,
        string $baseUrl = self::DEFAULT_BASE_URL,
        private readonly float $timeout = 15.0,
        private readonly int $maxRetries = 2,
        ?string $userAgent = null,
        ?string $transport = null,
        ?\Closure $sleep = null,
    ) {
        if (!preg_match('/^[a-z0-9][a-z0-9-]{0,31}$/', $partnerId)) {
            throw new \InvalidArgumentException('partnerId must be 1-32 lowercase letters, digits or hyphens, starting with a letter or digit');
        }
        if (trim($token) === '') {
            throw new \InvalidArgumentException('token is required');
        }
        $scheme = strtolower((string) parse_url($baseUrl, PHP_URL_SCHEME));
        if (!in_array($scheme, ['https', 'http'], true) || (string) parse_url($baseUrl, PHP_URL_HOST) === '') {
            throw new \InvalidArgumentException('baseUrl must be an absolute https URL');
        }
        if ($timeout <= 0) {
            throw new \InvalidArgumentException('timeout must be a positive number of seconds');
        }
        if ($maxRetries < 0) {
            throw new \InvalidArgumentException('maxRetries must not be negative');
        }
        $transport ??= extension_loaded('curl') ? 'curl' : 'stream';
        if (!in_array($transport, ['curl', 'stream'], true) || ($transport === 'curl' && !extension_loaded('curl'))) {
            throw new \InvalidArgumentException("transport must be 'curl' (with ext-curl) or 'stream'");
        }
        $this->partnerId = $partnerId;
        $this->baseUrl = rtrim($baseUrl, '/');
        $this->token = trim($token);
        $this->userAgent = 'zerexa-partner-sdk-php/' . self::VERSION . ($userAgent ? " $userAgent" : '');
        $this->transport = $transport;
        $this->sleep = $sleep ?? static function (float $seconds): void {
            usleep((int) round($seconds * 1_000_000));
        };
        $this->domains = new Domains($this);
        $this->dns = new Dns($this);
        $this->hostedZones = new HostedZones($this);
    }

    /** Keeps the token out of var_dump() and print_r(). */
    public function __debugInfo(): array
    {
        return ['partnerId' => $this->partnerId, 'baseUrl' => $this->baseUrl, 'transport' => $this->transport];
    }

    /** Quota pre-check. Partner registrations are unlimited except for banned accounts. @return array<string, mixed> */
    public function quota(string $email, string $domain): array
    {
        return $this->request('GET', 'quota', ['email' => Args::email('email', $email), 'domain' => Args::text('domain', $domain)]);
    }

    /**
     * Low-level call to /api/<partnerId>/<path>. Returns the decoded JSON body.
     *
     * @param array<string, scalar|null> $query
     * @param array<string, mixed>|null  $body
     * @return array<string, mixed>
     */
    public function request(string $method, string $path, array $query = [], ?array $body = null, ?bool $idempotent = null): array
    {
        $method = strtoupper($method);
        $idempotent ??= $method === 'GET';
        $url = $this->baseUrl . '/api/' . $this->partnerId . '/' . $path;
        $query = array_filter($query, static fn ($v) => $v !== null);
        if ($query !== []) {
            $url .= '?' . http_build_query(array_map(static fn ($v) => is_bool($v) ? ($v ? 'true' : 'false') : $v, $query), '', '&', PHP_QUERY_RFC3986);
        }
        $headers = [
            'Accept: application/json',
            'Authorization: Bearer ' . $this->token,
            'User-Agent: ' . $this->userAgent,
        ];
        $payload = null;
        if ($body !== null) {
            $headers[] = 'Content-Type: application/json';
            $payload = json_encode($body, JSON_UNESCAPED_SLASHES | JSON_UNESCAPED_UNICODE | JSON_THROW_ON_ERROR);
        }

        for ($attempt = 0; ; $attempt++) {
            try {
                [$status, $raw, $retryHeader] = $this->transport === 'curl'
                    ? $this->sendCurl($method, $url, $headers, $payload)
                    : $this->sendStream($method, $url, $headers, $payload);
            } catch (NetworkException $e) {
                if ($idempotent && $attempt < $this->maxRetries) {
                    ($this->sleep)($this->backoff($attempt));
                    continue;
                }
                throw $e;
            }

            $data = null;
            if ($raw !== '') {
                try {
                    $decoded = json_decode($raw, true, 512, JSON_THROW_ON_ERROR);
                    $data = is_array($decoded) && !array_is_list($decoded) ? $decoded : null;
                } catch (\JsonException) {
                    $data = null;
                }
            }
            $ok = $status >= 200 && $status < 300;
            if ($ok && $data !== null && ($data['success'] ?? true) !== false) {
                return $data;
            }

            $code = is_string($data['code'] ?? null) ? $data['code'] : ($ok ? 'INVALID_RESPONSE' : null);
            $message = is_string($data['error'] ?? null) && $data['error'] !== ''
                ? $data['error']
                : ($ok ? 'Response was not a JSON success body' : "HTTP $status");
            $retryAfter = self::retryAfter($data, $retryHeader);
            $error = new ApiException($message, $status, $code, $retryAfter, $data);

            $busy = in_array($code, self::BUSY_CODES, true);
            $transient = $idempotent && ($status === 502 || $status === 504 || ($status === 503 && $code === null));
            if (($busy || $transient) && $attempt < $this->maxRetries) {
                ($this->sleep)($retryAfter !== null ? min($retryAfter, self::MAX_RETRY_DELAY) : $this->backoff($attempt));
                continue;
            }
            throw $error;
        }
    }

    private function backoff(int $attempt): float
    {
        return min(0.5 * (2 ** $attempt), self::MAX_RETRY_DELAY);
    }

    /** @param array<string, mixed>|null $data */
    private static function retryAfter(?array $data, ?string $header): ?float
    {
        foreach ([$data['retryAfterSeconds'] ?? null, $header] as $value) {
            if ((is_int($value) || is_float($value) || (is_string($value) && is_numeric(trim($value)))) && (float) $value >= 0) {
                return (float) $value;
            }
        }
        return null;
    }

    /**
     * @param list<string> $headers
     * @return array{0: int, 1: string, 2: ?string}
     */
    private function sendCurl(string $method, string $url, array $headers, ?string $payload): array
    {
        $retryAfter = null;
        $ch = curl_init($url);
        curl_setopt_array($ch, [
            CURLOPT_CUSTOMREQUEST => $method,
            CURLOPT_HTTPHEADER => $headers,
            CURLOPT_RETURNTRANSFER => true,
            CURLOPT_FOLLOWLOCATION => false, // never resend the token to another host
            CURLOPT_TIMEOUT_MS => (int) ceil($this->timeout * 1000),
            CURLOPT_HEADERFUNCTION => static function ($ch, string $line) use (&$retryAfter): int {
                if (stripos($line, 'retry-after:') === 0) {
                    $retryAfter = trim(substr($line, 12));
                }
                return strlen($line);
            },
        ]);
        if ($payload !== null) {
            curl_setopt($ch, CURLOPT_POSTFIELDS, $payload);
        }
        $raw = curl_exec($ch);
        if ($raw === false) {
            $errno = curl_errno($ch);
            $message = curl_error($ch);
            curl_close($ch);
            $timeout = $errno === CURLE_OPERATION_TIMEDOUT;
            throw new NetworkException(
                $timeout ? sprintf('Request timed out after %g s', $this->timeout) : "Request failed: $message",
                $timeout,
            );
        }
        $status = (int) curl_getinfo($ch, CURLINFO_RESPONSE_CODE);
        curl_close($ch);
        return [$status, (string) $raw, $retryAfter];
    }

    /**
     * @param list<string> $headers
     * @return array{0: int, 1: string, 2: ?string}
     */
    private function sendStream(string $method, string $url, array $headers, ?string $payload): array
    {
        $context = stream_context_create(['http' => [
            'method' => $method,
            'header' => implode("\r\n", $headers),
            'content' => $payload ?? '',
            'timeout' => $this->timeout,
            'ignore_errors' => true,
            'follow_location' => 0, // never resend the token to another host
            'protocol_version' => 1.1,
        ]]);
        $warning = null;
        $started = microtime(true);
        set_error_handler(static function (int $no, string $message) use (&$warning): bool {
            $warning = $message;
            return true;
        });
        try {
            $stream = fopen($url, 'rb', false, $context);
            $raw = $stream === false ? false : stream_get_contents($stream);
            $meta = $stream === false ? [] : stream_get_meta_data($stream);
            if ($stream !== false) {
                fclose($stream);
            }
        } finally {
            restore_error_handler();
        }
        // A timeout while waiting for headers only shows up as a generic "HTTP request failed"
        // warning, so a failure that used up the whole time budget also counts as a timeout.
        $timedOut = ($meta['timed_out'] ?? false)
            || ($warning !== null && stripos($warning, 'timed out') !== false)
            || (($raw === false || ($meta['wrapper_data'] ?? []) === []) && microtime(true) - $started >= $this->timeout * 0.95);
        $responseHeaders = $meta['wrapper_data'] ?? [];
        if ($raw === false || $timedOut || $responseHeaders === []) {
            throw new NetworkException(
                $timedOut ? sprintf('Request timed out after %g s', $this->timeout) : 'Request failed: ' . ($warning ?? 'no response'),
                $timedOut,
            );
        }
        $status = 0;
        $retryAfter = null;
        foreach ($responseHeaders as $line) {
            if (preg_match('#^HTTP/\S+\s+(\d{3})#', $line, $m)) {
                $status = (int) $m[1]; // the last status line wins
            } elseif (stripos($line, 'retry-after:') === 0) {
                $retryAfter = trim(substr($line, 12));
            }
        }
        return [$status, (string) $raw, $retryAfter];
    }
}
