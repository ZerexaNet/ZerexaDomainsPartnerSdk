<?php

declare(strict_types=1);

namespace Zerexa\PartnerSdk;

/** No response arrived. */
final class NetworkException extends ZerexaException
{
    public function __construct(
        string $message,
        /** True when the request timed out. */
        public readonly bool $timeout = false,
        ?\Throwable $previous = null,
    ) {
        parent::__construct($message, 0, $previous);
    }
}
