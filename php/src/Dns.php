<?php

declare(strict_types=1);

namespace Zerexa\PartnerSdk;

/** Records of a domain on Zerexa DNS, or of a hosted zone (pass the zone as fqdn). */
final class Dns
{
    public function __construct(private readonly Client $client)
    {
    }

    /** @return array<string, mixed> */
    public function list(string $email, string $fqdn): array
    {
        return $this->client->request('GET', 'dns/records', ['email' => Args::email('email', $email), 'fqdn' => Args::text('fqdn', $fqdn)]);
    }

    /**
     * @param array<string, mixed> $record name, type, content, ttl?, priority?
     * @return array<string, mixed>
     */
    public function create(string $email, string $fqdn, array $record): array
    {
        return $this->client->request('POST', 'dns/records', body: [
            'email' => Args::email('email', $email), 'fqdn' => Args::text('fqdn', $fqdn),
            'action' => 'create', 'record' => Args::record($record),
        ]);
    }

    /**
     * The record name and type cannot change; delete and create instead.
     *
     * @param array<string, mixed> $record
     * @return array<string, mixed>
     */
    public function update(string $email, string $fqdn, string|int $id, array $record): array
    {
        return $this->client->request('POST', 'dns/records', body: [
            'email' => Args::email('email', $email), 'fqdn' => Args::text('fqdn', $fqdn),
            'action' => 'update', 'id' => Args::recordId($id), 'record' => Args::record($record),
        ]);
    }

    /** @return array<string, mixed> */
    public function delete(string $email, string $fqdn, string|int $id): array
    {
        return $this->client->request('POST', 'dns/records', body: [
            'email' => Args::email('email', $email), 'fqdn' => Args::text('fqdn', $fqdn),
            'action' => 'delete', 'id' => Args::recordId($id),
        ]);
    }
}
