<?php

declare(strict_types=1);

namespace Zerexa\PartnerSdk;

/** Domains registered through this partner. */
final class Domains
{
    public function __construct(private readonly Client $client)
    {
    }

    /**
     * Register a Zerexa suffix domain. Safe to retry: a repeat returns alreadyRegistered.
     *
     * @param list<string> $nameservers 2 to 10 host names; Client::ZEREXA_DNS_NAMESERVERS hosts on Zerexa DNS.
     * @return array<string, mixed>
     */
    public function register(string $email, string $subdomain, string $domain, array $nameservers, ?bool $whoisPrivacy = null): array
    {
        $body = [
            'email' => Args::email('email', $email),
            'subdomain' => Args::text('subdomain', $subdomain),
            'domain' => Args::text('domain', $domain),
            'nameservers' => Args::nameservers($nameservers),
        ];
        if ($whoisPrivacy !== null) {
            $body['whoisPrivacy'] = $whoisPrivacy;
        }
        return $this->client->request('POST', 'register', body: $body, idempotent: true);
    }

    /** @return array<string, mixed> */
    public function list(string $email): array
    {
        return $this->client->request('GET', 'domains', ['email' => Args::email('email', $email)]);
    }

    /** @return array<string, mixed> */
    public function get(string $email, string $fqdn): array
    {
        return $this->client->request('GET', 'domain', ['email' => Args::email('email', $email), 'fqdn' => Args::text('fqdn', $fqdn)]);
    }

    /**
     * Replace the nameservers, optionally switching WHOIS privacy too.
     *
     * @param list<string> $nameservers
     * @return array<string, mixed>
     */
    public function updateNameservers(string $email, string $fqdn, array $nameservers, ?bool $whoisPrivacy = null): array
    {
        $body = [
            'email' => Args::email('email', $email),
            'fqdn' => Args::text('fqdn', $fqdn),
            'nameservers' => Args::nameservers($nameservers),
        ];
        if ($whoisPrivacy !== null) {
            $body['whoisPrivacy'] = $whoisPrivacy;
        }
        return $this->client->request('POST', 'update', body: $body);
    }

    /** @return array<string, mixed> */
    public function setWhoisPrivacy(string $email, string $fqdn, bool $enabled): array
    {
        return $this->client->request('POST', 'whois-privacy', body: [
            'email' => Args::email('email', $email), 'fqdn' => Args::text('fqdn', $fqdn), 'enabled' => $enabled,
        ]);
    }

    /** @return array<string, mixed> */
    public function transfer(string $email, string $fqdn, string $recipientEmail): array
    {
        return $this->client->request('POST', 'transfer', body: [
            'email' => Args::email('email', $email),
            'fqdn' => Args::text('fqdn', $fqdn),
            'recipient_email' => Args::email('recipientEmail', $recipientEmail),
        ]);
    }

    /** @return array<string, mixed> */
    public function delete(string $email, string $fqdn): array
    {
        return $this->client->request('POST', 'delete', body: ['email' => Args::email('email', $email), 'fqdn' => Args::text('fqdn', $fqdn)]);
    }
}
