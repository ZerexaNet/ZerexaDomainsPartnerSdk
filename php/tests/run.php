<?php
// Dependency-free test runner: php tests/run.php
declare(strict_types=1);

require __DIR__ . '/../autoload.php';

use Zerexa\PartnerSdk\ApiException;
use Zerexa\PartnerSdk\Client;
use Zerexa\PartnerSdk\NetworkException;

const TOKEN = 'secret-inbound-token';

$state = tempnam(sys_get_temp_dir(), 'zerexa-stub-');
$port = 0;
for ($i = 0; $i < 20 && $port === 0; $i++) {
    $candidate = random_int(20000, 60000);
    $probe = @stream_socket_server("tcp://127.0.0.1:$candidate");
    if ($probe) {
        fclose($probe);
        $port = $candidate;
    }
}
$server = proc_open(
    [PHP_BINARY, '-S', "127.0.0.1:$port", __DIR__ . '/stub.php'],
    [['pipe', 'r'], ['file', PHP_OS_FAMILY === 'Windows' ? 'NUL' : '/dev/null', 'w'], ['file', PHP_OS_FAMILY === 'Windows' ? 'NUL' : '/dev/null', 'w']],
    $pipes,
    null,
    array_merge(getenv(), ['ZEREXA_STUB_STATE' => $state]),
);
register_shutdown_function(static function () use ($server, $state): void {
    proc_terminate($server);
    @unlink($state);
});
$base = "http://127.0.0.1:$port";
for ($i = 0; $i < 100; $i++) {
    $c = @fsockopen('127.0.0.1', $port);
    if ($c) {
        fclose($c);
        break;
    }
    usleep(50_000);
}

function reply(array ...$replies): void
{
    global $state;
    file_put_contents($state, json_encode(['replies' => $replies, 'calls' => []]));
}

function calls(): array
{
    global $state;
    return json_decode(file_get_contents($state), true)['calls'];
}

function ok(array $extra = []): array
{
    return ['status' => 200, 'body' => ['success' => true] + $extra];
}

$failures = 0;
$passed = 0;
function check(bool $cond, string $what): void
{
    if (!$cond) {
        throw new RuntimeException("assertion failed: $what");
    }
}

function test(string $name, callable $fn): void
{
    global $failures, $passed;
    try {
        $fn();
        $passed++;
        echo "ok - $name\n";
    } catch (Throwable $e) {
        $failures++;
        echo "not ok - $name\n  " . get_class($e) . ': ' . $e->getMessage() . "\n";
    }
}

function expectThrows(string $class, callable $fn): Throwable
{
    try {
        $fn();
    } catch (Throwable $e) {
        if ($e instanceof $class) {
            return $e;
        }
        throw new RuntimeException("expected $class, got " . get_class($e) . ': ' . $e->getMessage());
    }
    throw new RuntimeException("expected $class, nothing thrown");
}

foreach (['curl', 'stream'] as $transport) {
    $sleeps = [];
    $make = function (array $opts = []) use ($base, $transport, &$sleeps): Client {
        $sleeps = [];
        return new Client(...array_merge([
            'partnerId' => 'acme', 'token' => TOKEN, 'baseUrl' => $base, 'transport' => $transport,
            'sleep' => function (float $s) use (&$sleeps): void { $sleeps[] = $s; },
        ], $opts));
    };

    test("[$transport] every method hits the documented endpoint", function () use ($make) {
        $e = 'u@example.com';
        $fqdn = 'hello.fj.kg';
        $rec = ['name' => 'www.hello.fj.kg', 'type' => 'A', 'content' => '192.0.2.9', 'ttl' => 600];
        $cases = [
            [fn ($c) => $c->quota('U@Example.com', 'fj.kg'), 'GET', 'quota', ['email' => $e, 'domain' => 'fj.kg'], null],
            [fn ($c) => $c->domains->register($e, 'hello', 'fj.kg', Client::ZEREXA_DNS_NAMESERVERS, false), 'POST', 'register', [],
                ['email' => $e, 'subdomain' => 'hello', 'domain' => 'fj.kg', 'nameservers' => Client::ZEREXA_DNS_NAMESERVERS, 'whoisPrivacy' => false]],
            [fn ($c) => $c->domains->list($e), 'GET', 'domains', ['email' => $e], null],
            [fn ($c) => $c->domains->get($e, $fqdn), 'GET', 'domain', ['email' => $e, 'fqdn' => $fqdn], null],
            [fn ($c) => $c->domains->updateNameservers($e, $fqdn, ['a.example.net', 'b.example.net']), 'POST', 'update', [],
                ['email' => $e, 'fqdn' => $fqdn, 'nameservers' => ['a.example.net', 'b.example.net']]],
            [fn ($c) => $c->domains->setWhoisPrivacy($e, $fqdn, false), 'POST', 'whois-privacy', [], ['email' => $e, 'fqdn' => $fqdn, 'enabled' => false]],
            [fn ($c) => $c->domains->transfer($e, $fqdn, 'v@example.com'), 'POST', 'transfer', [], ['email' => $e, 'fqdn' => $fqdn, 'recipient_email' => 'v@example.com']],
            [fn ($c) => $c->domains->delete($e, $fqdn), 'POST', 'delete', [], ['email' => $e, 'fqdn' => $fqdn]],
            [fn ($c) => $c->dns->list($e, $fqdn), 'GET', 'dns/records', ['email' => $e, 'fqdn' => $fqdn], null],
            [fn ($c) => $c->dns->create($e, $fqdn, $rec), 'POST', 'dns/records', [], ['email' => $e, 'fqdn' => $fqdn, 'action' => 'create', 'record' => $rec]],
            [fn ($c) => $c->dns->update($e, $fqdn, 7, $rec), 'POST', 'dns/records', [], ['email' => $e, 'fqdn' => $fqdn, 'action' => 'update', 'id' => '7', 'record' => $rec]],
            [fn ($c) => $c->dns->delete($e, $fqdn, '7'), 'POST', 'dns/records', [], ['email' => $e, 'fqdn' => $fqdn, 'action' => 'delete', 'id' => '7']],
            [fn ($c) => $c->hostedZones->create($e, 'example.com'), 'POST', 'hosted-zones', [], ['email' => $e, 'domain' => 'example.com']],
            [fn ($c) => $c->hostedZones->list($e), 'GET', 'hosted-zones', ['email' => $e], null],
            [fn ($c) => $c->hostedZones->get($e, 'example.com'), 'GET', 'hosted-zone', ['email' => $e, 'domain' => 'example.com'], null],
            [fn ($c) => $c->hostedZones->transfer($e, 'example.com', 'v@example.com'), 'POST', 'hosted-zones/transfer', [],
                ['email' => $e, 'domain' => 'example.com', 'recipient_email' => 'v@example.com']],
            [fn ($c) => $c->hostedZones->delete($e, 'example.com'), 'POST', 'hosted-zones/delete', [], ['email' => $e, 'domain' => 'example.com']],
        ];
        foreach ($cases as [$run, $method, $path, $query, $body]) {
            reply(ok());
            $run($make());
            $calls = calls();
            check(count($calls) === 1, "$path: one call");
            [$got] = $calls;
            check($got['method'] === $method, "$path method");
            check($got['path'] === "/api/acme/$path", "$path path, got {$got['path']}");
            check($got['query'] === $query, "$path query " . json_encode($got['query']));
            check($got['body'] === $body, "$path body " . json_encode($got['body']));
            check($got['headers']['authorization'] === 'Bearer ' . TOKEN, "$path auth");
            check($got['headers']['user-agent'] === 'zerexa-partner-sdk-php/' . Client::VERSION, "$path ua");
            check(($got['headers']['content-type'] ?? null) === ($body === null ? null : 'application/json'), "$path content-type");
        }
    });

    test("[$transport] API error fields", function () use ($make) {
        reply(['status' => 403, 'body' => ['success' => false, 'code' => 'EMAIL_MISMATCH', 'error' => 'mismatch', 'banned' => true]]);
        $e = expectThrows(ApiException::class, fn () => $make()->domains->get('u@example.com', 'x.fj.kg'));
        check($e->status === 403 && $e->errorCode === 'EMAIL_MISMATCH' && $e->getMessage() === 'mismatch' && $e->isBanned(), 'fields');
    });

    test("[$transport] success false and non-JSON", function () use ($make) {
        reply(['status' => 200, 'body' => ['success' => false, 'code' => 'X', 'error' => 'nope']]);
        $e = expectThrows(ApiException::class, fn () => $make()->domains->list('u@example.com'));
        check($e->status === 200 && $e->errorCode === 'X', 'success false');
        reply(['status' => 400, 'body' => '<html>bad</html>']);
        $e = expectThrows(ApiException::class, fn () => $make()->domains->list('u@example.com'));
        check($e->status === 400 && $e->errorCode === null && $e->body === null, 'non-json');
    });

    test("[$transport] busy is retried after retryAfterSeconds", function () use ($make, &$sleeps) {
        reply(['status' => 409, 'body' => ['success' => false, 'code' => 'DOMAIN_BUSY', 'error' => 'busy', 'retryAfterSeconds' => 3]], ok(['alreadyRegistered' => true]));
        $r = $make()->domains->register('u@example.com', 'a', 'fj.kg', ['a.x.net', 'b.x.net']);
        check($r['alreadyRegistered'] === true && count(calls()) === 2 && $sleeps === [3.0], 'retried once after 3s');
    });

    test("[$transport] busy stops after maxRetries", function () use ($make) {
        reply(['status' => 409, 'body' => ['success' => false, 'code' => 'ACCOUNT_BUSY', 'error' => 'busy'], 'headers' => ['Retry-After' => '0']]);
        $e = expectThrows(ApiException::class, fn () => $make()->domains->list('u@example.com'));
        check($e->errorCode === 'ACCOUNT_BUSY' && $e->retryAfterSeconds === 0.0 && count(calls()) === 3, 'three attempts');
    });

    test("[$transport] 502 retried for GET, coded 503 not", function () use ($make, &$sleeps) {
        reply(['status' => 502, 'body' => ['success' => false, 'code' => 'DNS_PROVIDER_ERROR', 'error' => 'up']], ok());
        $make(['maxRetries' => 1])->dns->list('u@example.com', 'a.fj.kg');
        check(count(calls()) === 2 && $sleeps === [0.5], '502 retried with backoff');
        reply(['status' => 503, 'body' => ['success' => false, 'code' => 'NOXC_NOT_CONFIGURED', 'error' => 'off']]);
        expectThrows(ApiException::class, fn () => $make(['maxRetries' => 3])->domains->list('u@example.com'));
        check(count(calls()) === 1, 'coded 503 not retried');
    });

    test("[$transport] network failures retry only idempotent calls", function () use ($make, &$sleeps) {
        $e = expectThrows(NetworkException::class, fn () => $make(['baseUrl' => 'http://127.0.0.1:9'])->domains->list('u@example.com'));
        check(!$e->timeout && $sleeps === [0.5, 1.0], 'GET retried twice: ' . json_encode($sleeps));
        expectThrows(NetworkException::class, fn () => $make(['baseUrl' => 'http://127.0.0.1:9'])->domains->delete('u@example.com', 'a.fj.kg'));
        check($sleeps === [], 'delete never resent');
    });

    test("[$transport] timeout is reported", function () use ($make) {
        reply(['status' => 200, 'body' => ['success' => true], 'delay' => 1.5]);
        $e = expectThrows(NetworkException::class, fn () => $make(['timeout' => 0.3, 'maxRetries' => 0])->domains->list('u@example.com'));
        check($e->timeout, 'timeout flag');
        usleep(1_400_000); // let the single-threaded stub finish the slow reply
    });

    test("[$transport] redirects are not followed", function () use ($make) {
        reply(['status' => 302, 'body' => [], 'headers' => ['Location' => 'http://127.0.0.1:9/steal']]);
        $e = expectThrows(ApiException::class, fn () => $make()->domains->list('u@example.com'));
        check($e->status === 302 && count(calls()) === 1, 'not followed');
    });
}

test('invalid arguments throw before any request', function () use ($base) {
    reply(ok());
    $c = new Client('acme', TOKEN, $base);
    foreach ([
        fn () => $c->domains->list('not-an-email'),
        fn () => $c->domains->register('u@example.com', 'a', 'fj.kg', ['one']),
        fn () => $c->dns->update('u@example.com', 'a.fj.kg', '', ['name' => 'a']),
        fn () => $c->dns->create('u@example.com', 'a.fj.kg', ['a', 'b']),
        fn () => $c->domains->transfer('u@example.com', 'a.fj.kg', ''),
    ] as $fn) {
        expectThrows(InvalidArgumentException::class, $fn);
    }
    check(calls() === [], 'no requests');
});

test('constructor validation', function () {
    foreach ([['partnerId' => 'Bad_ID'], ['token' => ' '], ['baseUrl' => 'ftp://x'], ['maxRetries' => -1], ['timeout' => 0.0], ['transport' => 'socket']] as $bad) {
        expectThrows(InvalidArgumentException::class, fn () => new Client(...array_merge(['partnerId' => 'acme', 'token' => TOKEN], $bad)));
    }
});

test('token not in var_dump or print_r', function () {
    $c = new Client('acme', TOKEN);
    ob_start();
    var_dump($c);
    $dump = ob_get_clean() . print_r($c, true);
    check(!str_contains($dump, TOKEN), 'token hidden');
});

test('baseUrl with a path prefix', function () use ($base) {
    reply(ok(['domains' => []]));
    (new Client('acme', TOKEN, "$base/prefix/"))->domains->list('u@example.com');
    check(calls()[0]['path'] === '/prefix/api/acme/domains', 'prefixed path');
});

echo "\n$passed passed, $failures failed\n";
exit($failures === 0 ? 0 : 1);
