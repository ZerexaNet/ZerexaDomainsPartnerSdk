<?php

declare(strict_types=1);

namespace Zerexa\PartnerSdk;

/** Any domain hosted on Zerexa DNS through this partner. */
final class HostedZones
{
    public function __construct(private readonly Client $client)
    {
    }

    /**
     * Host a domain on Zerexa DNS. The server does not check ownership: verify it first. Safe to retry.
     *
     * @return array<string, mixed>
     */
    public function create(string $email, string $domain): array
    {
        return $this->client->request('POST', 'hosted-zones', body: [
            'email' => Args::email('email', $email), 'domain' => Args::text('domain', $domain),
        ], idempotent: true);
    }

    /** @return array<string, mixed> */
    public function list(string $email): array
    {
        return $this->client->request('GET', 'hosted-zones', ['email' => Args::email('email', $email)]);
    }

    /** @return array<string, mixed> */
    public function get(string $email, string $domain): array
    {
        return $this->client->request('GET', 'hosted-zone', ['email' => Args::email('email', $email), 'domain' => Args::text('domain', $domain)]);
    }

    /** @return array<string, mixed> */
    public function transfer(string $email, string $domain, string $recipientEmail): array
    {
        return $this->client->request('POST', 'hosted-zones/transfer', body: [
            'email' => Args::email('email', $email),
            'domain' => Args::text('domain', $domain),
            'recipient_email' => Args::email('recipientEmail', $recipientEmail),
        ]);
    }

    /** @return array<string, mixed> */
    public function delete(string $email, string $domain): array
    {
        return $this->client->request('POST', 'hosted-zones/delete', body: [
            'email' => Args::email('email', $email), 'domain' => Args::text('domain', $domain),
        ]);
    }
}
