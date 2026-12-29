# Slow transaction construction with a remote node: findings for Beldex core

Building a transaction (before the send-confirmation screen) takes 35-55 s on testnet with a remote node, and about
11 s on mainnet. The same send is about 1 s from a local node, which is why `beldex-wallet-cli` feels fast. Nearly all of the
time goes to one RPC that `wallet2` repeats on every construction attempt. This note covers what we measured, why it
happens, and what we suggest changing in core, ordered by impact.

Code references are to `Beldex-Coin/beldex` at `4d89104b3` (feature-privacy-token).

## Summary

| # | Change | Where | Effect measured |
|---|--------|-------|-----------------|
| 1 | Keep the rct output distribution between constructions; afterwards fetch only new blocks | `wallet2::get_rct_distribution` | 35 s → 1.6-2.9 s per send (testnet, public node) |
| 2 | Save it to disk | `wallet2` | first send after opening the wallet: 7.7 s → 2.9 s |
| 3 | Fetch it in the background once the wallet is synced | `WalletImpl::doRefresh` | first send no longer waits for it |
| 4 | Don't download it from nodes that can't return buckets | `wallet2::get_rct_distribution` | mainnet: ~10 s per send wasted today |
| 5 | Make the response smaller | daemon `GET_OUTPUT_DISTRIBUTION_BIN` | not implemented; 26 MB today |
| 6 | Cut repeated small RPCs | `NodeRPCProxy`, `wallet2::get_outs` | not implemented; ~0.25 s per round trip on a remote node |

beldex-gui currently carries changes 1-4 as `scripts/patches/0009-wallet2-cache-decoy-distribution.patch`. It can be used
as a reference implementation.

## What we measured

Testnet, public node `209.126.86.93:29091`, wallet with ~11,800 BDX unlocked, 1 BDX self-transfer:

- The distribution answer covers 4,380,145 blocks, with 4,831,992 native and 7,215 token outputs. The binary response is
  26 MB, and the JSON form is 8.7 MB.
- From the public node one full download took 7-28 s, depending on the node's load. From a local node it took 0.3-0.6 s.
- A send logged on 2026-12-04 took 54 s. The first distribution download took 20 s. The second hit the 30 s RPC timeout
  (`Operation timed out after 30000 milliseconds with 8977421 out of 26003466 bytes received`), after which decoys were
  picked without the distribution.
- Another send took 35 s (`create_transactions_2` at 11:40:45 to the last ring at 11:41:20).
- Mainnet (`publicnode4.rpcnode.stream:29095`): the node returns one unbucketed distribution. `get_rct_distribution` rejects
  it (`expected 2 bucketed results`) after about 9.6 s of downloading, on every send.

After changes 1-4, testnet against the same public node:

| Run | Build 1 | Build 2 | Build 3 |
|-----|---------|---------|---------|
| Before (log) | 35 s | – | – |
| No cache yet, build right after sync | 7.7 s | 2.4 s | 1.6 s |
| Reopened (cache loaded from disk) | 2.9 s | 1.6 s | 1.6 s |

The node accepted a transaction built from the cached distribution (txid
`68ae24587d2d8b2e11f1df157683744698381941e1d6dd0e4780313c3d600892`).

## 1. Keep the distribution between constructions

**Problem.** `wallet2::get_outs` calls `get_rct_distribution()` on every call, and that function requests
`get_output_distribution.bin` with `from_height = 0`. One send calls `get_outs` several times (`create_transactions_2`
builds the transaction at least twice to settle the fee), so the 26 MB answer is downloaded two or three times per send.
Nothing is kept.

**Change.** Keep the native and token buckets (cumulative offsets per block, plus `output_indices`) in `wallet2`. On the next
call:

- If the cache already covers the node's height, use it without any request.
- Otherwise request only from `from = cached_top + 1 - 100`, and join the answer onto what is kept.

**How the daemon answers `from_height > 0`.** This is what makes the join safe. In
`BlockchainLMDB::get_output_distribution` plus the RPC's non-cumulative conversion:

- `start_height == from_height`.
- `distribution[0]` is the cumulative count of outputs up to and including block `from`. Everything before it is folded
  in through `base`.
- `distribution[k]` for `k > 0` is the count in block `from + k`.
- `output_indices` holds only the outputs at heights `>= from`, in rank order.

So the join, per bucket, is:

```
i     = from - start_height
check   answer.distribution[0] == kept.offsets[i]     // else the chain changed: download everything
rank  = kept.offsets[i - 1]                            // outputs before block `from`
kept.offsets.resize(i);  kept.indices.resize(rank)
append  running sums of answer.distribution            // starting from distribution[0]
append  answer.output_indices
check   kept.offsets.back() == kept.indices.size()
```

Re-reading the last 100 blocks and comparing the cumulative count catches reorgs within that range. On any mismatch, fall
back to a full download.

**Verification.** Against a local testnet node, with the cache 1, 50 and 5,000 blocks behind the tip, the joined result was
identical, element by element, to a fresh full download. Each top-up took 0.04 s.

**Notes:**
- Downloads should use their own `http_client` (`copy_params_from` plus proxy). With beldex-gui's patch 0008,
  `wallet2::stop()` cancels the request in flight on `m_http_client`, and `WalletImpl` calls `stop()` around many calls.
- Raise the timeout for the full download (we use 5 minutes). At 30 s it often fails on public nodes, and decoys are then
  silently picked without the distribution.

## 2. Save it to disk

Without this, every wallet open downloads the full 26 MB again, and a send made soon after opening waits for it. We store
it next to the wallet as `.output-distribution-<network>.cache`, shared by all wallets of that network in that folder. The
format is varints, with per-block counts and index deltas instead of absolute values, so the file is 13.6 MB rather than
~100 MB in memory. It is public chain data, and the first top-up checks it against the node, so a stale or foreign file
only costs a full download.

We save after a full download, every 720 new blocks, and when the wallet closes.

## 3. Fetch it in the background once synced

In `WalletImpl::doRefresh`, after a successful refresh with `m_synchronized`, and not for watch-only wallets, call a
`wallet2` method that starts the download or top-up on a separate thread if the cache is behind the node.
`get_rct_distribution` then waits for that download, if one is running, instead of starting another. Close (`~wallet2`)
must cancel it and wait. We also add an environment switch to turn it off (`BELDEX_WALLET_DECOY_PREFETCH=0`).

The download runs on its own connection and thread, so it holds neither the wallet's RPC lock nor its refresh lock. (An
earlier version of this note blamed it for "Show seed & keys" taking one to three minutes on a new wallet. The cause was in
the desktop app: it paused a running scan for such calls, but not one that began a moment later. Fixed there.)

## 4. Don't download from nodes that can't return buckets

`get_rct_distribution` checks `rpc_version < {1, 19}`, but every current node passes that check. Older nodes, including the
mainnet public nodes today, answer with a single unbucketed distribution, which the code then rejects after downloading
all of it. Two fixes, either is enough:

- Raise the version check to the RPC version that added `filter_type` buckets, so old nodes are skipped before any
  download.
- Or remember, per node, that the answer had no buckets, and don't ask that node again. This is what patch 0009 does,
  because it works without knowing the version number.

## 5. Make the response smaller (daemon)

Most of the 26 MB is `output_indices` for the native bucket: one 64-bit index per native output (4.8 M). On testnet only
7,215 outputs are tokens, so the native list is "every amount-0 index except the token ones". Options:

- Send only the token bucket's indices. The wallet derives native ranks as the complement, or the daemon returns the gaps.
- Delta-encode the indices with varints, as `compress` already does for `distribution`. Indices are ascending, so most
  deltas are 1 byte. Our disk file uses this and is half the size.

Either option would make even the first full download a few MB.

## 6. Repeated small RPCs

After changes 1-4, a 1-input, 2-output send against the public node makes about 7-9 sequential requests at ~0.25-0.3 s
each:

| Request | Note |
|---------|------|
| `hard_fork_info` from `WalletImpl::createTransactionMultDest` | `NodeRPCProxy::get_hardfork_version()` is not cached at all; it could be cached per height like `get_height` |
| 2-3 `json_rpc` calls before fee estimation (`get_info` / `hard_fork_info` for `use_fork_rules`) | `get_earliest_height` is cached after its first call; `get_height` is cached for 30 s |
| `json_rpc` at the start of `get_outs` (height / RPC version) | |
| `get_output_blacklist.bin` per `get_outs` call | could be cached per height |
| `get_outs.bin` per construction pass | needed |

Caching the hard-fork version and the blacklist per height would remove 2-4 round trips, roughly 0.5-1 s per send on a
remote node. We haven't implemented this.

## Smaller issues found on the way

- When the distribution download fails, `get_outs` logs `More than 5% of outputs are blacklisted (N/0)` on every send,
  because it compares against `total_rct_offsets`, which is 0 without a distribution. This is misleading in logs.
- `get_rct_distribution` copies all six vectors to the caller on each call (~100 MB). That is acceptable, but returning a
  shared read-only snapshot would avoid it.
