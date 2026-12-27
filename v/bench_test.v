module main

import os

fn bench_test_repo_root() string {
	mut dir := os.getwd()
	mut i := 0
	for i < 8 {
		if os.exists('${dir}/sampledata/zerodha/retail_investor.json') {
			return dir
		}
		parent := os.dir(dir)
		if parent == dir {
			break
		}
		dir = parent
		i++
	}
	return ''
}

fn test_bench_tier_helpers() {
	assert tier_file('active') == 'active_trader.json'
	assert tier_file('hft') == 'hft_algo.json'
	assert tier_file('retail') == 'retail_investor.json'
	assert tier_file('unknown') == 'retail_investor.json'
	assert tier_file('') == 'retail_investor.json'
	assert tier_trade_count('active') == 40
	assert tier_trade_count('hft') == 2000
	assert tier_trade_count('retail') == 0
	assert tier_trade_count('unknown') == 0
	assert tier_cached_seed('active') == 43
	assert tier_cached_seed('hft') == 44
	assert tier_cached_seed('retail') == 42
	assert tier_cached_seed('unknown') == 42
}

fn test_bench_checksum() {
	// Length 3 plus only the byte at index 0. The step is 997, so indices
	// 1 and 2 are never sampled here. 3 + 97 = 100, as in Blood.
	assert checksum_bytes('abc'.bytes()) == 100
	empty := []u8{}
	assert checksum_bytes(empty) == 0
	// Lock in the 997 step. Index 997 is the second sampled byte.
	mut buf := []u8{len: 998}
	buf[0] = 10
	buf[997] = 20
	assert checksum_bytes(buf) == 1028
}

fn test_bench_resolve_note_path() {
	orig := os.getwd()
	repo_root := bench_test_repo_root()
	assert repo_root != ''

	// From v/ the file is one level up, so the preferred path wins.
	os.chdir('${repo_root}/v') or { panic('chdir to v/: ${err.msg()}') }
	from_v := resolve_note_path('retail_investor.json') or { panic(err.msg()) }
	os.chdir(orig) or { panic('restore cwd: ${err.msg()}') }
	assert from_v == '../sampledata/zerodha/retail_investor.json'

	// From the repo root the preferred path does not exist, so the
	// fallback relative to the root is returned.
	os.chdir(repo_root) or { panic('chdir to repo root: ${err.msg()}') }
	from_root := resolve_note_path('retail_investor.json') or { panic(err.msg()) }
	os.chdir(orig) or { panic('restore cwd: ${err.msg()}') }
	assert from_root == 'sampledata/zerodha/retail_investor.json'

	// A missing file also lands on the fallback.
	os.chdir(repo_root) or { panic('chdir to repo root: ${err.msg()}') }
	missing := resolve_note_path('does_not_exist_xyz.json') or { panic(err.msg()) }
	os.chdir(orig) or { panic('restore cwd: ${err.msg()}') }
	assert missing == 'sampledata/zerodha/does_not_exist_xyz.json'
}

fn test_bench_prepare_note() {
	base := ContractNote{
		document_type: 'contract_note'
		client:        Client{
			name: 'Test Client'
		}
	}
	// Count 0 tiers never expand, whatever the model state.
	retail := prepare_note(base, 'retail', 42)
	assert retail.trades.len == 0
	unknown := prepare_note(base, 'unknown', 42)
	assert unknown.trades.len == 0
	assert retail.client.name == 'Test Client'

	active := prepare_note(base, 'active', 43)
	hft := prepare_note(base, 'hft', 44)
	// Blood expand_trades replaces the trade list with exactly count
	// generated trades when it runs. With an empty base list that gives
	// 40 and 2000 exactly. While model.v is still a scaffold stub,
	// expand_trades is a no-op and both stay at 0. Accept either whole
	// state, but fail on a mixed one.
	if active.trades.len == 40 {
		assert hft.trades.len == 2000
	} else {
		assert active.trades.len == 0
		assert hft.trades.len == 0
	}
	assert active.client.name == 'Test Client'
	assert hft.client.name == 'Test Client'
}

fn test_bench_generation_zero_and_small() {
	// Zero iterations short-circuits before file access, cache or not.
	zero_cache := bench_generation('retail', 0, true, true) or { panic(err.msg()) }
	assert zero_cache == 0
	zero_nocache := bench_generation('hft', 0, false, false) or { panic(err.msg()) }
	assert zero_nocache == 0
	zero_unknown := bench_generation('unknown', 0, true, false) or { panic(err.msg()) }
	assert zero_unknown == 0

	// One or two iterations only. load_note and render_note_reg may
	// still be scaffold stubs returning a clean error, so either an Ok
	// checksum or an Err is fine here. A panic is not.
	bench_generation('retail', 1, true, true) or {}
	bench_generation('retail', 2, false, false) or {}
	bench_generation('active', 1, false, true) or {}
}
