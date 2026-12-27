/* Made by tools/library_module.py from crypto.library: do not change it by hand. The functions of module 8.
 * Include paths and options that change the library's types must be the same here as for the module.
 *
 *     const crypto_api_t *crypto = crypto_api(module_start(MODULE_ID_CRYPTO, &core)); // NULL: no module, or it is older than this file
 *     crypto->mbedtls_sha256(...);
 *
 * With CRYPTO_ORIGINAL_NAMES defined before this is included, mbedtls_sha256(...) calls the module as well, so existing code needs no change. For that,
 * define the variable: const crypto_api_t *crypto;  Set it before the first call, and again after each update of the module. */
#ifndef CRYPTO_MODULE_H
#define CRYPTO_MODULE_H
#include <stddef.h>
#include <stdint.h>
#include "firmoire_abi.h"
#include "mbedtls/sha256.h"
#include "mbedtls/md.h"
#include "mbedtls/aes.h"
#include "mbedtls/gcm.h"
#include "mbedtls/base64.h"
#include "mbedtls/ecp.h"
#include "mbedtls/ecdsa.h"
#include "mbedtls/ecdh.h"
#include "mbedtls/bignum.h"
#include "crypto_random.h"

#define MODULE_ID_CRYPTO 8u

#ifdef __cplusplus
#define CRYPTO_TYPE(function) __typeof__(::function)
#else
#define CRYPTO_TYPE(function) __typeof__(function)
#endif
/* New functions are only added at the end */
typedef struct {
    uint32_t size;
    CRYPTO_TYPE(mbedtls_sha256) *mbedtls_sha256;
    CRYPTO_TYPE(mbedtls_sha256_clone) *mbedtls_sha256_clone;
    CRYPTO_TYPE(mbedtls_sha256_finish) *mbedtls_sha256_finish;
    CRYPTO_TYPE(mbedtls_sha256_free) *mbedtls_sha256_free;
    CRYPTO_TYPE(mbedtls_sha256_init) *mbedtls_sha256_init;
    CRYPTO_TYPE(mbedtls_sha256_starts) *mbedtls_sha256_starts;
    CRYPTO_TYPE(mbedtls_sha256_update) *mbedtls_sha256_update;
    CRYPTO_TYPE(mbedtls_md_hmac) *mbedtls_md_hmac;
    CRYPTO_TYPE(mbedtls_md_hmac_finish) *mbedtls_md_hmac_finish;
    CRYPTO_TYPE(mbedtls_md_hmac_reset) *mbedtls_md_hmac_reset;
    CRYPTO_TYPE(mbedtls_md_hmac_starts) *mbedtls_md_hmac_starts;
    CRYPTO_TYPE(mbedtls_md_hmac_update) *mbedtls_md_hmac_update;
    CRYPTO_TYPE(mbedtls_md_info_from_type) *mbedtls_md_info_from_type;
    CRYPTO_TYPE(mbedtls_aes_crypt_ecb) *mbedtls_aes_crypt_ecb;
    CRYPTO_TYPE(mbedtls_aes_free) *mbedtls_aes_free;
    CRYPTO_TYPE(mbedtls_aes_init) *mbedtls_aes_init;
    CRYPTO_TYPE(mbedtls_aes_setkey_dec) *mbedtls_aes_setkey_dec;
    CRYPTO_TYPE(mbedtls_aes_setkey_enc) *mbedtls_aes_setkey_enc;
    CRYPTO_TYPE(mbedtls_gcm_auth_decrypt) *mbedtls_gcm_auth_decrypt;
    CRYPTO_TYPE(mbedtls_gcm_crypt_and_tag) *mbedtls_gcm_crypt_and_tag;
    CRYPTO_TYPE(mbedtls_gcm_finish) *mbedtls_gcm_finish;
    CRYPTO_TYPE(mbedtls_gcm_free) *mbedtls_gcm_free;
    CRYPTO_TYPE(mbedtls_gcm_init) *mbedtls_gcm_init;
    CRYPTO_TYPE(mbedtls_gcm_setkey) *mbedtls_gcm_setkey;
    CRYPTO_TYPE(mbedtls_gcm_starts) *mbedtls_gcm_starts;
    CRYPTO_TYPE(mbedtls_gcm_update) *mbedtls_gcm_update;
    CRYPTO_TYPE(mbedtls_gcm_update_ad) *mbedtls_gcm_update_ad;
    CRYPTO_TYPE(mbedtls_base64_decode) *mbedtls_base64_decode;
    CRYPTO_TYPE(mbedtls_base64_encode) *mbedtls_base64_encode;
    CRYPTO_TYPE(mbedtls_ecdsa_can_do) *mbedtls_ecdsa_can_do;
    CRYPTO_TYPE(mbedtls_ecdsa_free) *mbedtls_ecdsa_free;
    CRYPTO_TYPE(mbedtls_ecdsa_from_keypair) *mbedtls_ecdsa_from_keypair;
    CRYPTO_TYPE(mbedtls_ecdsa_genkey) *mbedtls_ecdsa_genkey;
    CRYPTO_TYPE(mbedtls_ecdsa_init) *mbedtls_ecdsa_init;
    CRYPTO_TYPE(mbedtls_ecdsa_read_signature) *mbedtls_ecdsa_read_signature;
    CRYPTO_TYPE(mbedtls_ecdsa_read_signature_restartable) *mbedtls_ecdsa_read_signature_restartable;
    CRYPTO_TYPE(mbedtls_ecdsa_sign) *mbedtls_ecdsa_sign;
    CRYPTO_TYPE(mbedtls_ecdsa_sign_det_ext) *mbedtls_ecdsa_sign_det_ext;
    CRYPTO_TYPE(mbedtls_ecdsa_sign_det_restartable) *mbedtls_ecdsa_sign_det_restartable;
    CRYPTO_TYPE(mbedtls_ecdsa_sign_restartable) *mbedtls_ecdsa_sign_restartable;
    CRYPTO_TYPE(mbedtls_ecdsa_verify) *mbedtls_ecdsa_verify;
    CRYPTO_TYPE(mbedtls_ecdsa_verify_restartable) *mbedtls_ecdsa_verify_restartable;
    CRYPTO_TYPE(mbedtls_ecdsa_write_signature) *mbedtls_ecdsa_write_signature;
    CRYPTO_TYPE(mbedtls_ecdsa_write_signature_restartable) *mbedtls_ecdsa_write_signature_restartable;
    CRYPTO_TYPE(mbedtls_ecdh_calc_secret) *mbedtls_ecdh_calc_secret;
    CRYPTO_TYPE(mbedtls_ecdh_can_do) *mbedtls_ecdh_can_do;
    CRYPTO_TYPE(mbedtls_ecdh_compute_shared) *mbedtls_ecdh_compute_shared;
    CRYPTO_TYPE(mbedtls_ecdh_free) *mbedtls_ecdh_free;
    CRYPTO_TYPE(mbedtls_ecdh_gen_public) *mbedtls_ecdh_gen_public;
    CRYPTO_TYPE(mbedtls_ecdh_get_grp_id) *mbedtls_ecdh_get_grp_id;
    CRYPTO_TYPE(mbedtls_ecdh_get_params) *mbedtls_ecdh_get_params;
    CRYPTO_TYPE(mbedtls_ecdh_init) *mbedtls_ecdh_init;
    CRYPTO_TYPE(mbedtls_ecdh_make_params) *mbedtls_ecdh_make_params;
    CRYPTO_TYPE(mbedtls_ecdh_make_public) *mbedtls_ecdh_make_public;
    CRYPTO_TYPE(mbedtls_ecdh_read_params) *mbedtls_ecdh_read_params;
    CRYPTO_TYPE(mbedtls_ecdh_read_public) *mbedtls_ecdh_read_public;
    CRYPTO_TYPE(mbedtls_ecdh_setup) *mbedtls_ecdh_setup;
    CRYPTO_TYPE(mbedtls_ecp_check_privkey) *mbedtls_ecp_check_privkey;
    CRYPTO_TYPE(mbedtls_ecp_check_pub_priv) *mbedtls_ecp_check_pub_priv;
    CRYPTO_TYPE(mbedtls_ecp_check_pubkey) *mbedtls_ecp_check_pubkey;
    CRYPTO_TYPE(mbedtls_ecp_copy) *mbedtls_ecp_copy;
    CRYPTO_TYPE(mbedtls_ecp_curve_info_from_grp_id) *mbedtls_ecp_curve_info_from_grp_id;
    CRYPTO_TYPE(mbedtls_ecp_curve_info_from_name) *mbedtls_ecp_curve_info_from_name;
    CRYPTO_TYPE(mbedtls_ecp_curve_info_from_tls_id) *mbedtls_ecp_curve_info_from_tls_id;
    CRYPTO_TYPE(mbedtls_ecp_curve_list) *mbedtls_ecp_curve_list;
    CRYPTO_TYPE(mbedtls_ecp_export) *mbedtls_ecp_export;
    CRYPTO_TYPE(mbedtls_ecp_gen_key) *mbedtls_ecp_gen_key;
    CRYPTO_TYPE(mbedtls_ecp_gen_keypair) *mbedtls_ecp_gen_keypair;
    CRYPTO_TYPE(mbedtls_ecp_gen_keypair_base) *mbedtls_ecp_gen_keypair_base;
    CRYPTO_TYPE(mbedtls_ecp_gen_privkey) *mbedtls_ecp_gen_privkey;
    CRYPTO_TYPE(mbedtls_ecp_get_type) *mbedtls_ecp_get_type;
    CRYPTO_TYPE(mbedtls_ecp_group_copy) *mbedtls_ecp_group_copy;
    CRYPTO_TYPE(mbedtls_ecp_group_free) *mbedtls_ecp_group_free;
    CRYPTO_TYPE(mbedtls_ecp_group_init) *mbedtls_ecp_group_init;
    CRYPTO_TYPE(mbedtls_ecp_group_load) *mbedtls_ecp_group_load;
    CRYPTO_TYPE(mbedtls_ecp_grp_id_list) *mbedtls_ecp_grp_id_list;
    CRYPTO_TYPE(mbedtls_ecp_is_zero) *mbedtls_ecp_is_zero;
    CRYPTO_TYPE(mbedtls_ecp_keypair_calc_public) *mbedtls_ecp_keypair_calc_public;
    CRYPTO_TYPE(mbedtls_ecp_keypair_free) *mbedtls_ecp_keypair_free;
    CRYPTO_TYPE(mbedtls_ecp_keypair_get_group_id) *mbedtls_ecp_keypair_get_group_id;
    CRYPTO_TYPE(mbedtls_ecp_keypair_init) *mbedtls_ecp_keypair_init;
    CRYPTO_TYPE(mbedtls_ecp_mul) *mbedtls_ecp_mul;
    CRYPTO_TYPE(mbedtls_ecp_mul_restartable) *mbedtls_ecp_mul_restartable;
    CRYPTO_TYPE(mbedtls_ecp_muladd) *mbedtls_ecp_muladd;
    CRYPTO_TYPE(mbedtls_ecp_muladd_restartable) *mbedtls_ecp_muladd_restartable;
    CRYPTO_TYPE(mbedtls_ecp_point_cmp) *mbedtls_ecp_point_cmp;
    CRYPTO_TYPE(mbedtls_ecp_point_free) *mbedtls_ecp_point_free;
    CRYPTO_TYPE(mbedtls_ecp_point_init) *mbedtls_ecp_point_init;
    CRYPTO_TYPE(mbedtls_ecp_point_read_binary) *mbedtls_ecp_point_read_binary;
    CRYPTO_TYPE(mbedtls_ecp_point_read_string) *mbedtls_ecp_point_read_string;
    CRYPTO_TYPE(mbedtls_ecp_point_write_binary) *mbedtls_ecp_point_write_binary;
    CRYPTO_TYPE(mbedtls_ecp_read_key) *mbedtls_ecp_read_key;
    CRYPTO_TYPE(mbedtls_ecp_set_public_key) *mbedtls_ecp_set_public_key;
    CRYPTO_TYPE(mbedtls_ecp_set_zero) *mbedtls_ecp_set_zero;
    CRYPTO_TYPE(mbedtls_ecp_tls_read_group) *mbedtls_ecp_tls_read_group;
    CRYPTO_TYPE(mbedtls_ecp_tls_read_group_id) *mbedtls_ecp_tls_read_group_id;
    CRYPTO_TYPE(mbedtls_ecp_tls_read_point) *mbedtls_ecp_tls_read_point;
    CRYPTO_TYPE(mbedtls_ecp_tls_write_group) *mbedtls_ecp_tls_write_group;
    CRYPTO_TYPE(mbedtls_ecp_tls_write_point) *mbedtls_ecp_tls_write_point;
    CRYPTO_TYPE(mbedtls_ecp_write_key) *mbedtls_ecp_write_key;
    CRYPTO_TYPE(mbedtls_ecp_write_key_ext) *mbedtls_ecp_write_key_ext;
    CRYPTO_TYPE(mbedtls_ecp_write_public_key) *mbedtls_ecp_write_public_key;
    CRYPTO_TYPE(mbedtls_mpi_add_abs) *mbedtls_mpi_add_abs;
    CRYPTO_TYPE(mbedtls_mpi_add_int) *mbedtls_mpi_add_int;
    CRYPTO_TYPE(mbedtls_mpi_add_mpi) *mbedtls_mpi_add_mpi;
    CRYPTO_TYPE(mbedtls_mpi_bitlen) *mbedtls_mpi_bitlen;
    CRYPTO_TYPE(mbedtls_mpi_cmp_abs) *mbedtls_mpi_cmp_abs;
    CRYPTO_TYPE(mbedtls_mpi_cmp_int) *mbedtls_mpi_cmp_int;
    CRYPTO_TYPE(mbedtls_mpi_cmp_mpi) *mbedtls_mpi_cmp_mpi;
    CRYPTO_TYPE(mbedtls_mpi_copy) *mbedtls_mpi_copy;
    CRYPTO_TYPE(mbedtls_mpi_div_int) *mbedtls_mpi_div_int;
    CRYPTO_TYPE(mbedtls_mpi_div_mpi) *mbedtls_mpi_div_mpi;
    CRYPTO_TYPE(mbedtls_mpi_exp_mod) *mbedtls_mpi_exp_mod;
    CRYPTO_TYPE(mbedtls_mpi_fill_random) *mbedtls_mpi_fill_random;
    CRYPTO_TYPE(mbedtls_mpi_free) *mbedtls_mpi_free;
    CRYPTO_TYPE(mbedtls_mpi_gcd) *mbedtls_mpi_gcd;
    CRYPTO_TYPE(mbedtls_mpi_get_bit) *mbedtls_mpi_get_bit;
    CRYPTO_TYPE(mbedtls_mpi_grow) *mbedtls_mpi_grow;
    CRYPTO_TYPE(mbedtls_mpi_init) *mbedtls_mpi_init;
    CRYPTO_TYPE(mbedtls_mpi_inv_mod) *mbedtls_mpi_inv_mod;
    CRYPTO_TYPE(mbedtls_mpi_lsb) *mbedtls_mpi_lsb;
    CRYPTO_TYPE(mbedtls_mpi_lset) *mbedtls_mpi_lset;
    CRYPTO_TYPE(mbedtls_mpi_lt_mpi_ct) *mbedtls_mpi_lt_mpi_ct;
    CRYPTO_TYPE(mbedtls_mpi_mod_int) *mbedtls_mpi_mod_int;
    CRYPTO_TYPE(mbedtls_mpi_mod_mpi) *mbedtls_mpi_mod_mpi;
    CRYPTO_TYPE(mbedtls_mpi_mul_int) *mbedtls_mpi_mul_int;
    CRYPTO_TYPE(mbedtls_mpi_mul_mpi) *mbedtls_mpi_mul_mpi;
    CRYPTO_TYPE(mbedtls_mpi_random) *mbedtls_mpi_random;
    CRYPTO_TYPE(mbedtls_mpi_read_binary) *mbedtls_mpi_read_binary;
    CRYPTO_TYPE(mbedtls_mpi_read_binary_le) *mbedtls_mpi_read_binary_le;
    CRYPTO_TYPE(mbedtls_mpi_read_string) *mbedtls_mpi_read_string;
    CRYPTO_TYPE(mbedtls_mpi_safe_cond_assign) *mbedtls_mpi_safe_cond_assign;
    CRYPTO_TYPE(mbedtls_mpi_safe_cond_swap) *mbedtls_mpi_safe_cond_swap;
    CRYPTO_TYPE(mbedtls_mpi_set_bit) *mbedtls_mpi_set_bit;
    CRYPTO_TYPE(mbedtls_mpi_shift_l) *mbedtls_mpi_shift_l;
    CRYPTO_TYPE(mbedtls_mpi_shift_r) *mbedtls_mpi_shift_r;
    CRYPTO_TYPE(mbedtls_mpi_shrink) *mbedtls_mpi_shrink;
    CRYPTO_TYPE(mbedtls_mpi_size) *mbedtls_mpi_size;
    CRYPTO_TYPE(mbedtls_mpi_sub_abs) *mbedtls_mpi_sub_abs;
    CRYPTO_TYPE(mbedtls_mpi_sub_int) *mbedtls_mpi_sub_int;
    CRYPTO_TYPE(mbedtls_mpi_sub_mpi) *mbedtls_mpi_sub_mpi;
    CRYPTO_TYPE(mbedtls_mpi_swap) *mbedtls_mpi_swap;
    CRYPTO_TYPE(mbedtls_mpi_write_binary) *mbedtls_mpi_write_binary;
    CRYPTO_TYPE(mbedtls_mpi_write_binary_le) *mbedtls_mpi_write_binary_le;
    CRYPTO_TYPE(mbedtls_mpi_write_string) *mbedtls_mpi_write_string;
    CRYPTO_TYPE(crypto_random) *crypto_random;
} crypto_api_t;

static inline const crypto_api_t *crypto_api(const module_entry_t *module) {
    const crypto_api_t *api = module ? (const crypto_api_t *)module->exports : NULL;
    return api && api->size >= sizeof *api ? api : NULL;
}
/* For firmware that also works with older modules: take module->exports, and ask before you call one of the newer functions */
#define CRYPTO_HAS(api, function) ((api)->size >= sizeof(uint32_t) + CRYPTO_AT_##function * sizeof(void *))
enum {
    CRYPTO_AT_mbedtls_sha256 = 1,
    CRYPTO_AT_mbedtls_sha256_clone,
    CRYPTO_AT_mbedtls_sha256_finish,
    CRYPTO_AT_mbedtls_sha256_free,
    CRYPTO_AT_mbedtls_sha256_init,
    CRYPTO_AT_mbedtls_sha256_starts,
    CRYPTO_AT_mbedtls_sha256_update,
    CRYPTO_AT_mbedtls_md_hmac,
    CRYPTO_AT_mbedtls_md_hmac_finish,
    CRYPTO_AT_mbedtls_md_hmac_reset,
    CRYPTO_AT_mbedtls_md_hmac_starts,
    CRYPTO_AT_mbedtls_md_hmac_update,
    CRYPTO_AT_mbedtls_md_info_from_type,
    CRYPTO_AT_mbedtls_aes_crypt_ecb,
    CRYPTO_AT_mbedtls_aes_free,
    CRYPTO_AT_mbedtls_aes_init,
    CRYPTO_AT_mbedtls_aes_setkey_dec,
    CRYPTO_AT_mbedtls_aes_setkey_enc,
    CRYPTO_AT_mbedtls_gcm_auth_decrypt,
    CRYPTO_AT_mbedtls_gcm_crypt_and_tag,
    CRYPTO_AT_mbedtls_gcm_finish,
    CRYPTO_AT_mbedtls_gcm_free,
    CRYPTO_AT_mbedtls_gcm_init,
    CRYPTO_AT_mbedtls_gcm_setkey,
    CRYPTO_AT_mbedtls_gcm_starts,
    CRYPTO_AT_mbedtls_gcm_update,
    CRYPTO_AT_mbedtls_gcm_update_ad,
    CRYPTO_AT_mbedtls_base64_decode,
    CRYPTO_AT_mbedtls_base64_encode,
    CRYPTO_AT_mbedtls_ecdsa_can_do,
    CRYPTO_AT_mbedtls_ecdsa_free,
    CRYPTO_AT_mbedtls_ecdsa_from_keypair,
    CRYPTO_AT_mbedtls_ecdsa_genkey,
    CRYPTO_AT_mbedtls_ecdsa_init,
    CRYPTO_AT_mbedtls_ecdsa_read_signature,
    CRYPTO_AT_mbedtls_ecdsa_read_signature_restartable,
    CRYPTO_AT_mbedtls_ecdsa_sign,
    CRYPTO_AT_mbedtls_ecdsa_sign_det_ext,
    CRYPTO_AT_mbedtls_ecdsa_sign_det_restartable,
    CRYPTO_AT_mbedtls_ecdsa_sign_restartable,
    CRYPTO_AT_mbedtls_ecdsa_verify,
    CRYPTO_AT_mbedtls_ecdsa_verify_restartable,
    CRYPTO_AT_mbedtls_ecdsa_write_signature,
    CRYPTO_AT_mbedtls_ecdsa_write_signature_restartable,
    CRYPTO_AT_mbedtls_ecdh_calc_secret,
    CRYPTO_AT_mbedtls_ecdh_can_do,
    CRYPTO_AT_mbedtls_ecdh_compute_shared,
    CRYPTO_AT_mbedtls_ecdh_free,
    CRYPTO_AT_mbedtls_ecdh_gen_public,
    CRYPTO_AT_mbedtls_ecdh_get_grp_id,
    CRYPTO_AT_mbedtls_ecdh_get_params,
    CRYPTO_AT_mbedtls_ecdh_init,
    CRYPTO_AT_mbedtls_ecdh_make_params,
    CRYPTO_AT_mbedtls_ecdh_make_public,
    CRYPTO_AT_mbedtls_ecdh_read_params,
    CRYPTO_AT_mbedtls_ecdh_read_public,
    CRYPTO_AT_mbedtls_ecdh_setup,
    CRYPTO_AT_mbedtls_ecp_check_privkey,
    CRYPTO_AT_mbedtls_ecp_check_pub_priv,
    CRYPTO_AT_mbedtls_ecp_check_pubkey,
    CRYPTO_AT_mbedtls_ecp_copy,
    CRYPTO_AT_mbedtls_ecp_curve_info_from_grp_id,
    CRYPTO_AT_mbedtls_ecp_curve_info_from_name,
    CRYPTO_AT_mbedtls_ecp_curve_info_from_tls_id,
    CRYPTO_AT_mbedtls_ecp_curve_list,
    CRYPTO_AT_mbedtls_ecp_export,
    CRYPTO_AT_mbedtls_ecp_gen_key,
    CRYPTO_AT_mbedtls_ecp_gen_keypair,
    CRYPTO_AT_mbedtls_ecp_gen_keypair_base,
    CRYPTO_AT_mbedtls_ecp_gen_privkey,
    CRYPTO_AT_mbedtls_ecp_get_type,
    CRYPTO_AT_mbedtls_ecp_group_copy,
    CRYPTO_AT_mbedtls_ecp_group_free,
    CRYPTO_AT_mbedtls_ecp_group_init,
    CRYPTO_AT_mbedtls_ecp_group_load,
    CRYPTO_AT_mbedtls_ecp_grp_id_list,
    CRYPTO_AT_mbedtls_ecp_is_zero,
    CRYPTO_AT_mbedtls_ecp_keypair_calc_public,
    CRYPTO_AT_mbedtls_ecp_keypair_free,
    CRYPTO_AT_mbedtls_ecp_keypair_get_group_id,
    CRYPTO_AT_mbedtls_ecp_keypair_init,
    CRYPTO_AT_mbedtls_ecp_mul,
    CRYPTO_AT_mbedtls_ecp_mul_restartable,
    CRYPTO_AT_mbedtls_ecp_muladd,
    CRYPTO_AT_mbedtls_ecp_muladd_restartable,
    CRYPTO_AT_mbedtls_ecp_point_cmp,
    CRYPTO_AT_mbedtls_ecp_point_free,
    CRYPTO_AT_mbedtls_ecp_point_init,
    CRYPTO_AT_mbedtls_ecp_point_read_binary,
    CRYPTO_AT_mbedtls_ecp_point_read_string,
    CRYPTO_AT_mbedtls_ecp_point_write_binary,
    CRYPTO_AT_mbedtls_ecp_read_key,
    CRYPTO_AT_mbedtls_ecp_set_public_key,
    CRYPTO_AT_mbedtls_ecp_set_zero,
    CRYPTO_AT_mbedtls_ecp_tls_read_group,
    CRYPTO_AT_mbedtls_ecp_tls_read_group_id,
    CRYPTO_AT_mbedtls_ecp_tls_read_point,
    CRYPTO_AT_mbedtls_ecp_tls_write_group,
    CRYPTO_AT_mbedtls_ecp_tls_write_point,
    CRYPTO_AT_mbedtls_ecp_write_key,
    CRYPTO_AT_mbedtls_ecp_write_key_ext,
    CRYPTO_AT_mbedtls_ecp_write_public_key,
    CRYPTO_AT_mbedtls_mpi_add_abs,
    CRYPTO_AT_mbedtls_mpi_add_int,
    CRYPTO_AT_mbedtls_mpi_add_mpi,
    CRYPTO_AT_mbedtls_mpi_bitlen,
    CRYPTO_AT_mbedtls_mpi_cmp_abs,
    CRYPTO_AT_mbedtls_mpi_cmp_int,
    CRYPTO_AT_mbedtls_mpi_cmp_mpi,
    CRYPTO_AT_mbedtls_mpi_copy,
    CRYPTO_AT_mbedtls_mpi_div_int,
    CRYPTO_AT_mbedtls_mpi_div_mpi,
    CRYPTO_AT_mbedtls_mpi_exp_mod,
    CRYPTO_AT_mbedtls_mpi_fill_random,
    CRYPTO_AT_mbedtls_mpi_free,
    CRYPTO_AT_mbedtls_mpi_gcd,
    CRYPTO_AT_mbedtls_mpi_get_bit,
    CRYPTO_AT_mbedtls_mpi_grow,
    CRYPTO_AT_mbedtls_mpi_init,
    CRYPTO_AT_mbedtls_mpi_inv_mod,
    CRYPTO_AT_mbedtls_mpi_lsb,
    CRYPTO_AT_mbedtls_mpi_lset,
    CRYPTO_AT_mbedtls_mpi_lt_mpi_ct,
    CRYPTO_AT_mbedtls_mpi_mod_int,
    CRYPTO_AT_mbedtls_mpi_mod_mpi,
    CRYPTO_AT_mbedtls_mpi_mul_int,
    CRYPTO_AT_mbedtls_mpi_mul_mpi,
    CRYPTO_AT_mbedtls_mpi_random,
    CRYPTO_AT_mbedtls_mpi_read_binary,
    CRYPTO_AT_mbedtls_mpi_read_binary_le,
    CRYPTO_AT_mbedtls_mpi_read_string,
    CRYPTO_AT_mbedtls_mpi_safe_cond_assign,
    CRYPTO_AT_mbedtls_mpi_safe_cond_swap,
    CRYPTO_AT_mbedtls_mpi_set_bit,
    CRYPTO_AT_mbedtls_mpi_shift_l,
    CRYPTO_AT_mbedtls_mpi_shift_r,
    CRYPTO_AT_mbedtls_mpi_shrink,
    CRYPTO_AT_mbedtls_mpi_size,
    CRYPTO_AT_mbedtls_mpi_sub_abs,
    CRYPTO_AT_mbedtls_mpi_sub_int,
    CRYPTO_AT_mbedtls_mpi_sub_mpi,
    CRYPTO_AT_mbedtls_mpi_swap,
    CRYPTO_AT_mbedtls_mpi_write_binary,
    CRYPTO_AT_mbedtls_mpi_write_binary_le,
    CRYPTO_AT_mbedtls_mpi_write_string,
    CRYPTO_AT_crypto_random,
};

/* The types must be as in the module */
#ifdef __cplusplus
#define CRYPTO_SAME(type, bytes) static_assert(sizeof(type) == bytes, "compiled with other options than the module")
#else
#define CRYPTO_SAME(type, bytes) _Static_assert(sizeof(type) == bytes, "compiled with other options than the module")
#endif
CRYPTO_SAME(mbedtls_cipher_id_t, 1);
CRYPTO_SAME(mbedtls_ecdh_side, 1);
CRYPTO_SAME(mbedtls_ecdh_variant, 1);
CRYPTO_SAME(mbedtls_ecp_curve_type, 1);
CRYPTO_SAME(mbedtls_ecp_group_id, 1);
CRYPTO_SAME(mbedtls_md_type_t, 1);
CRYPTO_SAME(mbedtls_operation_t, 1);
CRYPTO_SAME(struct mbedtls_aes_context, 280);
CRYPTO_SAME(struct mbedtls_cipher_context_t, 56);
CRYPTO_SAME(struct mbedtls_cipher_info_t, 8);
CRYPTO_SAME(struct mbedtls_ecdh_context, 164);
CRYPTO_SAME(struct mbedtls_ecdh_context_mbed, 160);
CRYPTO_SAME(struct mbedtls_ecp_curve_info, 12);
CRYPTO_SAME(struct mbedtls_ecp_group, 96);
CRYPTO_SAME(struct mbedtls_ecp_keypair, 128);
CRYPTO_SAME(struct mbedtls_ecp_point, 24);
CRYPTO_SAME(struct mbedtls_gcm_context, 384);
CRYPTO_SAME(struct mbedtls_md_context_t, 12);
CRYPTO_SAME(struct mbedtls_mpi, 8);
CRYPTO_SAME(struct mbedtls_sha256_context, 104);

#ifdef CRYPTO_ORIGINAL_NAMES
extern const crypto_api_t *crypto;
#define mbedtls_sha256 (crypto->mbedtls_sha256)
#define mbedtls_sha256_clone (crypto->mbedtls_sha256_clone)
#define mbedtls_sha256_finish (crypto->mbedtls_sha256_finish)
#define mbedtls_sha256_free (crypto->mbedtls_sha256_free)
#define mbedtls_sha256_init (crypto->mbedtls_sha256_init)
#define mbedtls_sha256_starts (crypto->mbedtls_sha256_starts)
#define mbedtls_sha256_update (crypto->mbedtls_sha256_update)
#define mbedtls_md_hmac (crypto->mbedtls_md_hmac)
#define mbedtls_md_hmac_finish (crypto->mbedtls_md_hmac_finish)
#define mbedtls_md_hmac_reset (crypto->mbedtls_md_hmac_reset)
#define mbedtls_md_hmac_starts (crypto->mbedtls_md_hmac_starts)
#define mbedtls_md_hmac_update (crypto->mbedtls_md_hmac_update)
#define mbedtls_md_info_from_type (crypto->mbedtls_md_info_from_type)
#define mbedtls_aes_crypt_ecb (crypto->mbedtls_aes_crypt_ecb)
#define mbedtls_aes_free (crypto->mbedtls_aes_free)
#define mbedtls_aes_init (crypto->mbedtls_aes_init)
#define mbedtls_aes_setkey_dec (crypto->mbedtls_aes_setkey_dec)
#define mbedtls_aes_setkey_enc (crypto->mbedtls_aes_setkey_enc)
#define mbedtls_gcm_auth_decrypt (crypto->mbedtls_gcm_auth_decrypt)
#define mbedtls_gcm_crypt_and_tag (crypto->mbedtls_gcm_crypt_and_tag)
#define mbedtls_gcm_finish (crypto->mbedtls_gcm_finish)
#define mbedtls_gcm_free (crypto->mbedtls_gcm_free)
#define mbedtls_gcm_init (crypto->mbedtls_gcm_init)
#define mbedtls_gcm_setkey (crypto->mbedtls_gcm_setkey)
#define mbedtls_gcm_starts (crypto->mbedtls_gcm_starts)
#define mbedtls_gcm_update (crypto->mbedtls_gcm_update)
#define mbedtls_gcm_update_ad (crypto->mbedtls_gcm_update_ad)
#define mbedtls_base64_decode (crypto->mbedtls_base64_decode)
#define mbedtls_base64_encode (crypto->mbedtls_base64_encode)
#define mbedtls_ecdsa_can_do (crypto->mbedtls_ecdsa_can_do)
#define mbedtls_ecdsa_free (crypto->mbedtls_ecdsa_free)
#define mbedtls_ecdsa_from_keypair (crypto->mbedtls_ecdsa_from_keypair)
#define mbedtls_ecdsa_genkey (crypto->mbedtls_ecdsa_genkey)
#define mbedtls_ecdsa_init (crypto->mbedtls_ecdsa_init)
#define mbedtls_ecdsa_read_signature (crypto->mbedtls_ecdsa_read_signature)
#define mbedtls_ecdsa_read_signature_restartable (crypto->mbedtls_ecdsa_read_signature_restartable)
#define mbedtls_ecdsa_sign (crypto->mbedtls_ecdsa_sign)
#define mbedtls_ecdsa_sign_det_ext (crypto->mbedtls_ecdsa_sign_det_ext)
#define mbedtls_ecdsa_sign_det_restartable (crypto->mbedtls_ecdsa_sign_det_restartable)
#define mbedtls_ecdsa_sign_restartable (crypto->mbedtls_ecdsa_sign_restartable)
#define mbedtls_ecdsa_verify (crypto->mbedtls_ecdsa_verify)
#define mbedtls_ecdsa_verify_restartable (crypto->mbedtls_ecdsa_verify_restartable)
#define mbedtls_ecdsa_write_signature (crypto->mbedtls_ecdsa_write_signature)
#define mbedtls_ecdsa_write_signature_restartable (crypto->mbedtls_ecdsa_write_signature_restartable)
#define mbedtls_ecdh_calc_secret (crypto->mbedtls_ecdh_calc_secret)
#define mbedtls_ecdh_can_do (crypto->mbedtls_ecdh_can_do)
#define mbedtls_ecdh_compute_shared (crypto->mbedtls_ecdh_compute_shared)
#define mbedtls_ecdh_free (crypto->mbedtls_ecdh_free)
#define mbedtls_ecdh_gen_public (crypto->mbedtls_ecdh_gen_public)
#define mbedtls_ecdh_get_grp_id (crypto->mbedtls_ecdh_get_grp_id)
#define mbedtls_ecdh_get_params (crypto->mbedtls_ecdh_get_params)
#define mbedtls_ecdh_init (crypto->mbedtls_ecdh_init)
#define mbedtls_ecdh_make_params (crypto->mbedtls_ecdh_make_params)
#define mbedtls_ecdh_make_public (crypto->mbedtls_ecdh_make_public)
#define mbedtls_ecdh_read_params (crypto->mbedtls_ecdh_read_params)
#define mbedtls_ecdh_read_public (crypto->mbedtls_ecdh_read_public)
#define mbedtls_ecdh_setup (crypto->mbedtls_ecdh_setup)
#define mbedtls_ecp_check_privkey (crypto->mbedtls_ecp_check_privkey)
#define mbedtls_ecp_check_pub_priv (crypto->mbedtls_ecp_check_pub_priv)
#define mbedtls_ecp_check_pubkey (crypto->mbedtls_ecp_check_pubkey)
#define mbedtls_ecp_copy (crypto->mbedtls_ecp_copy)
#define mbedtls_ecp_curve_info_from_grp_id (crypto->mbedtls_ecp_curve_info_from_grp_id)
#define mbedtls_ecp_curve_info_from_name (crypto->mbedtls_ecp_curve_info_from_name)
#define mbedtls_ecp_curve_info_from_tls_id (crypto->mbedtls_ecp_curve_info_from_tls_id)
#define mbedtls_ecp_curve_list (crypto->mbedtls_ecp_curve_list)
#define mbedtls_ecp_export (crypto->mbedtls_ecp_export)
#define mbedtls_ecp_gen_key (crypto->mbedtls_ecp_gen_key)
#define mbedtls_ecp_gen_keypair (crypto->mbedtls_ecp_gen_keypair)
#define mbedtls_ecp_gen_keypair_base (crypto->mbedtls_ecp_gen_keypair_base)
#define mbedtls_ecp_gen_privkey (crypto->mbedtls_ecp_gen_privkey)
#define mbedtls_ecp_get_type (crypto->mbedtls_ecp_get_type)
#define mbedtls_ecp_group_copy (crypto->mbedtls_ecp_group_copy)
#define mbedtls_ecp_group_free (crypto->mbedtls_ecp_group_free)
#define mbedtls_ecp_group_init (crypto->mbedtls_ecp_group_init)
#define mbedtls_ecp_group_load (crypto->mbedtls_ecp_group_load)
#define mbedtls_ecp_grp_id_list (crypto->mbedtls_ecp_grp_id_list)
#define mbedtls_ecp_is_zero (crypto->mbedtls_ecp_is_zero)
#define mbedtls_ecp_keypair_calc_public (crypto->mbedtls_ecp_keypair_calc_public)
#define mbedtls_ecp_keypair_free (crypto->mbedtls_ecp_keypair_free)
#define mbedtls_ecp_keypair_get_group_id (crypto->mbedtls_ecp_keypair_get_group_id)
#define mbedtls_ecp_keypair_init (crypto->mbedtls_ecp_keypair_init)
#define mbedtls_ecp_mul (crypto->mbedtls_ecp_mul)
#define mbedtls_ecp_mul_restartable (crypto->mbedtls_ecp_mul_restartable)
#define mbedtls_ecp_muladd (crypto->mbedtls_ecp_muladd)
#define mbedtls_ecp_muladd_restartable (crypto->mbedtls_ecp_muladd_restartable)
#define mbedtls_ecp_point_cmp (crypto->mbedtls_ecp_point_cmp)
#define mbedtls_ecp_point_free (crypto->mbedtls_ecp_point_free)
#define mbedtls_ecp_point_init (crypto->mbedtls_ecp_point_init)
#define mbedtls_ecp_point_read_binary (crypto->mbedtls_ecp_point_read_binary)
#define mbedtls_ecp_point_read_string (crypto->mbedtls_ecp_point_read_string)
#define mbedtls_ecp_point_write_binary (crypto->mbedtls_ecp_point_write_binary)
#define mbedtls_ecp_read_key (crypto->mbedtls_ecp_read_key)
#define mbedtls_ecp_set_public_key (crypto->mbedtls_ecp_set_public_key)
#define mbedtls_ecp_set_zero (crypto->mbedtls_ecp_set_zero)
#define mbedtls_ecp_tls_read_group (crypto->mbedtls_ecp_tls_read_group)
#define mbedtls_ecp_tls_read_group_id (crypto->mbedtls_ecp_tls_read_group_id)
#define mbedtls_ecp_tls_read_point (crypto->mbedtls_ecp_tls_read_point)
#define mbedtls_ecp_tls_write_group (crypto->mbedtls_ecp_tls_write_group)
#define mbedtls_ecp_tls_write_point (crypto->mbedtls_ecp_tls_write_point)
#define mbedtls_ecp_write_key (crypto->mbedtls_ecp_write_key)
#define mbedtls_ecp_write_key_ext (crypto->mbedtls_ecp_write_key_ext)
#define mbedtls_ecp_write_public_key (crypto->mbedtls_ecp_write_public_key)
#define mbedtls_mpi_add_abs (crypto->mbedtls_mpi_add_abs)
#define mbedtls_mpi_add_int (crypto->mbedtls_mpi_add_int)
#define mbedtls_mpi_add_mpi (crypto->mbedtls_mpi_add_mpi)
#define mbedtls_mpi_bitlen (crypto->mbedtls_mpi_bitlen)
#define mbedtls_mpi_cmp_abs (crypto->mbedtls_mpi_cmp_abs)
#define mbedtls_mpi_cmp_int (crypto->mbedtls_mpi_cmp_int)
#define mbedtls_mpi_cmp_mpi (crypto->mbedtls_mpi_cmp_mpi)
#define mbedtls_mpi_copy (crypto->mbedtls_mpi_copy)
#define mbedtls_mpi_div_int (crypto->mbedtls_mpi_div_int)
#define mbedtls_mpi_div_mpi (crypto->mbedtls_mpi_div_mpi)
#define mbedtls_mpi_exp_mod (crypto->mbedtls_mpi_exp_mod)
#define mbedtls_mpi_fill_random (crypto->mbedtls_mpi_fill_random)
#define mbedtls_mpi_free (crypto->mbedtls_mpi_free)
#define mbedtls_mpi_gcd (crypto->mbedtls_mpi_gcd)
#define mbedtls_mpi_get_bit (crypto->mbedtls_mpi_get_bit)
#define mbedtls_mpi_grow (crypto->mbedtls_mpi_grow)
#define mbedtls_mpi_init (crypto->mbedtls_mpi_init)
#define mbedtls_mpi_inv_mod (crypto->mbedtls_mpi_inv_mod)
#define mbedtls_mpi_lsb (crypto->mbedtls_mpi_lsb)
#define mbedtls_mpi_lset (crypto->mbedtls_mpi_lset)
#define mbedtls_mpi_lt_mpi_ct (crypto->mbedtls_mpi_lt_mpi_ct)
#define mbedtls_mpi_mod_int (crypto->mbedtls_mpi_mod_int)
#define mbedtls_mpi_mod_mpi (crypto->mbedtls_mpi_mod_mpi)
#define mbedtls_mpi_mul_int (crypto->mbedtls_mpi_mul_int)
#define mbedtls_mpi_mul_mpi (crypto->mbedtls_mpi_mul_mpi)
#define mbedtls_mpi_random (crypto->mbedtls_mpi_random)
#define mbedtls_mpi_read_binary (crypto->mbedtls_mpi_read_binary)
#define mbedtls_mpi_read_binary_le (crypto->mbedtls_mpi_read_binary_le)
#define mbedtls_mpi_read_string (crypto->mbedtls_mpi_read_string)
#define mbedtls_mpi_safe_cond_assign (crypto->mbedtls_mpi_safe_cond_assign)
#define mbedtls_mpi_safe_cond_swap (crypto->mbedtls_mpi_safe_cond_swap)
#define mbedtls_mpi_set_bit (crypto->mbedtls_mpi_set_bit)
#define mbedtls_mpi_shift_l (crypto->mbedtls_mpi_shift_l)
#define mbedtls_mpi_shift_r (crypto->mbedtls_mpi_shift_r)
#define mbedtls_mpi_shrink (crypto->mbedtls_mpi_shrink)
#define mbedtls_mpi_size (crypto->mbedtls_mpi_size)
#define mbedtls_mpi_sub_abs (crypto->mbedtls_mpi_sub_abs)
#define mbedtls_mpi_sub_int (crypto->mbedtls_mpi_sub_int)
#define mbedtls_mpi_sub_mpi (crypto->mbedtls_mpi_sub_mpi)
#define mbedtls_mpi_swap (crypto->mbedtls_mpi_swap)
#define mbedtls_mpi_write_binary (crypto->mbedtls_mpi_write_binary)
#define mbedtls_mpi_write_binary_le (crypto->mbedtls_mpi_write_binary_le)
#define mbedtls_mpi_write_string (crypto->mbedtls_mpi_write_string)
#define crypto_random (crypto->crypto_random)
#endif
#endif
