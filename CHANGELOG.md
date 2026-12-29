# Changelog

All notable changes to this project will be documented in this file.

The format is based on [Keep a Changelog](https://keepachangelog.com/en/1.0.0/),
and this project adheres to [Semantic Versioning](https://semver.org/spec/v2.0.0.html).

## [Unreleased]

## [0.1.0] - 2026-12-29

### Added
- **Unified Waypoint Storage (`sks_ess_waypoints`)**: Merged spawn (`id = 1`), server warps (`2..999` with overflow to `1000+`), and personal homes (`1000+`) with `v1 -> v2` migration and O(1) in-memory indexes.
- **Dual-Overload Waypoint Commands**: Strict action `/home` and `/warp` commands (`go`, `del`, `set`, `list`) with `<id: int>` / `<name: string>` dual overloads, `[ID:<id>] <name>` display tags, protected spawn (`id = 1`), and `/spawn [set]`.
- **Self-Contained `TeleportEngine`**: Warmup/cooldown management (supporting `cooldownOwnerXuid`), disconnect/crash rollback table (`sks_ess_tp_rollbacks`), fall grace period, and `TeleportSystem`-aligned async safe `/rtp` with ActionBar loading progress.
- **TPA, Back & Utilities**: Added `/tpa <to|here|accept|deny|list>` with optional `ModalForm` prompts, `/back` (death + teleport round-trip with void protection), `/nick` (`set`/`reset`), and `/suicide` (alias `/die`) with `zh_CN` and `en_US` language files.
- **Public Contract & PAPI**: Header-only `IEssentialsService` / `PreTeleportEvent` (`sks-essentials-api`), optional `SKS-Ranks` permission/limit integration, and `sks_nick`, `sks_homes_count`, `sks_homes_max` placeholders.

### Changed
- Initialize `SKS-Essentials` repository from `Shulker-Studio/levilamina-mod-template` (AGPL-3.0).
