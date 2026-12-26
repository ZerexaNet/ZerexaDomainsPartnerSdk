<?php
// Router for `php -S`: answers from a scripted queue in ZEREXA_STUB_STATE and logs each request.
$stateFile = getenv('ZEREXA_STUB_STATE');
$fp = fopen($stateFile, 'c+');
flock($fp, LOCK_EX);
$state = json_decode(stream_get_contents($fp) ?: '{"replies":[],"calls":[]}', true);
$raw = file_get_contents('php://input');
$headers = [];
foreach ($_SERVER as $k => $v) {
    if (str_starts_with($k, 'HTTP_')) {
        $headers[strtolower(str_replace('_', '-', substr($k, 5)))] = $v;
    }
}
if (isset($_SERVER['CONTENT_TYPE'])) {
    $headers['content-type'] = $_SERVER['CONTENT_TYPE'];
}
$state['calls'][] = [
    'method' => $_SERVER['REQUEST_METHOD'],
    'path' => parse_url($_SERVER['REQUEST_URI'], PHP_URL_PATH),
    'query' => $_GET,
    'headers' => $headers,
    'body' => $raw === '' ? null : json_decode($raw, true),
];
$reply = count($state['replies']) > 1 ? array_shift($state['replies']) : ($state['replies'][0] ?? ['status' => 500, 'body' => []]);
ftruncate($fp, 0);
rewind($fp);
fwrite($fp, json_encode($state));
flock($fp, LOCK_UN);
fclose($fp);
if (!empty($reply['delay'])) {
    usleep((int) ($reply['delay'] * 1_000_000));
}
http_response_code($reply['status']);
header('Content-Type: application/json');
foreach ($reply['headers'] ?? [] as $k => $v) {
    header("$k: $v");
}
echo is_string($reply['body']) ? $reply['body'] : json_encode($reply['body']);
return true;
