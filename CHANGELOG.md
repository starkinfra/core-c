# Changelog

All notable changes to this project will be documented in this file.

The format is based on [Keep a Changelog](https://keepachangelog.com/en/1.0.0/)
and this project adheres to the following versioning pattern:

Given a version number MAJOR.MINOR.PATCH, increment:

- MAJOR version when **breaking changes** are introduced;
- MINOR version when **backwards compatible changes** are introduced;
- PATCH version when backwards compatible bug **fixes** are implemented.


## [Unreleased]

## [0.1.0] - 2026-09-15
### Added
- Request signing, URL and header assembly, User-Agent, Accept-Language
- Project, Organization, MarketplaceApp and public users
- Transport callback interface; optional libcurl transport
- REST shapes with envelope unwrapping, cursor pagination, status mapping
- Inbound signature verification with the sorted-keys fallback and public-key cache
- camelCase/snake_case/kebab-case, API cast, query-string encoding, wire date forms
- Opaque JSON handle over vendored, symbol-prefixed cJSON 1.7.18
