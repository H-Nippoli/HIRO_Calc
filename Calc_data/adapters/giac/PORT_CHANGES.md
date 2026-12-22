# Dentaku Giac port changes

## 2026-12-03: defer Pi constant construction in staged `kusual.cc`

The generated/staged Giac copy replaces three constant initializers that read
`cst_pi` during dynamic initialization:

- `cst_two_pi_storage(2*cst_pi)` constructs the Pi identifier locally.
- `cst_pi_over_2_storage(cst_pi*gen_inv_2)` constructs the Pi identifier locally.
- `cst_inv_pi_storage(symb_inv(cst_pi))` constructs the Pi identifier locally.

`cst_pi` is dynamically initialized in another translation unit, so it can
still be zero when `kusual.cc` initializes these objects. The staged patch uses
`gen(_IDNT_pi())` at each site to avoid reading that cross-translation-unit
object during initialization. The vendor snapshot and its recorded hashes are
left unchanged; only the generated build/staging copy receives this port fix.
