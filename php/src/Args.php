<?php

declare(strict_types=1);

namespace Zerexa\PartnerSdk;

/** @internal Argument checks shared by the resource classes. */
final class Args
{
    public static function text(string $name, mixed $value): string
    {
        if (!is_string($value) || trim($value) === '') {
            throw new \InvalidArgumentException("$name is required");
        }
        return trim($value);
    }

    public static function email(string $name, mixed $value): string
    {
        $email = strtolower(self::text($name, $value));
        if (!preg_match('/^[^\s@]+@[^\s@]+\.[^\s@]+$/', $email)) {
            throw new \InvalidArgumentException("$name is not a valid email address");
        }
        return $email;
    }

    /** @return list<string> */
    public static function nameservers(mixed $value): array
    {
        if (!is_array($value) || count($value) < 2 || count($value) > 10) {
            throw new \InvalidArgumentException('nameservers must be an array of 2 to 10 host names');
        }
        $out = [];
        foreach ($value as $item) {
            if (!is_string($item) || trim($item) === '') {
                throw new \InvalidArgumentException('nameservers must not contain empty host names');
            }
            $out[] = trim($item);
        }
        return $out;
    }

    /** @return array<string, mixed> */
    public static function record(mixed $value): array
    {
        if (!is_array($value) || $value === [] || array_is_list($value)) {
            throw new \InvalidArgumentException('record must be an array with name, type and content');
        }
        return $value;
    }

    public static function recordId(mixed $value): string
    {
        if ((!is_string($value) && !is_int($value)) || trim((string) $value) === '') {
            throw new \InvalidArgumentException('id is required (use the id returned by dns->list)');
        }
        return (string) $value;
    }
}
