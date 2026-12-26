<?php

declare(strict_types=1);

namespace Zerexa\PartnerSdk;

/** The server answered with an error status, or with "success": false. */
final class ApiException extends ZerexaException
{
    /**
     * @param array<string, mixed>|null $body
     */
    public function __construct(
        string $message,
        /** HTTP status code. */
        public readonly int $status,
        /** Server error code such as DOMAIN_NOT_FOUND, or null. */
        public readonly ?string $errorCode = null,
        /** Seconds the server asked to wait before retrying, when given. */
        public readonly ?float $retryAfterSeconds = null,
        /** Decoded response body, or null when it was not JSON. */
        public readonly ?array $body = null,
    ) {
        parent::__construct($message, $status);
    }

    /** True for a banned account. */
    public function isBanned(): bool
    {
        return ($this->body['banned'] ?? false) === true;
    }
}
