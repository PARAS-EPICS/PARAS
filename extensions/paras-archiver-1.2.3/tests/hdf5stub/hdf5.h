/* SPDX-License-Identifier: LicenseRef-PARAS */
/**
 * @file hdf5.h
 * @brief Stand-in for \<hdf5.h>: only the declarations Archiver/HDF5Storage.cpp
 *        uses, matching the HDF5 1.10+ C API (hid_t is 64-bit).
 *
 * It lets `make check-archiver-hdf5` compile the hybrid store on machines
 * without the HDF5 development package, and links against a runtime libhdf5
 * when one is present (HDF5_STUB_LIB). Real builds use the installed \<hdf5.h>.
 */
#ifndef PARAS_HDF5_STUB_H
#define PARAS_HDF5_STUB_H

#include <stdint.h>
#include <stddef.h>
#include <sys/types.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef int64_t hid_t;
typedef int herr_t;
typedef int htri_t;
typedef unsigned long long hsize_t;
typedef long long hssize_t;

/** @brief HDF5 stub: H5F_scope_t. */
typedef enum H5F_scope_t { H5F_SCOPE_LOCAL = 0, H5F_SCOPE_GLOBAL = 1 } H5F_scope_t;
/** @brief HDF5 stub: H5S_seloper_t. */
typedef enum H5S_seloper_t { H5S_SELECT_NOOP = -1, H5S_SELECT_SET = 0 } H5S_seloper_t;
/** @brief HDF5 stub: H5T_str_t. */
typedef enum H5T_str_t { H5T_STR_NULLTERM = 0, H5T_STR_NULLPAD = 1, H5T_STR_SPACEPAD = 2 } H5T_str_t;
typedef herr_t (*H5E_auto2_t)(hid_t stack, void* client_data);

#define H5P_DEFAULT ((hid_t)0)
#define H5S_ALL ((hid_t)0)
#define H5E_DEFAULT ((hid_t)0)
#define H5F_ACC_RDONLY 0x0000u
#define H5F_ACC_RDWR 0x0001u
#define H5F_ACC_TRUNC 0x0002u
#define H5F_ACC_EXCL 0x0004u
#define H5S_UNLIMITED ((hsize_t)(hssize_t)(-1))

herr_t H5open(void);
herr_t H5Eget_auto2(hid_t estack_id, H5E_auto2_t* func, void** client_data);
herr_t H5Eset_auto2(hid_t estack_id, H5E_auto2_t func, void* client_data);

hid_t H5Fcreate(const char* name, unsigned flags, hid_t fcpl, hid_t fapl);
hid_t H5Fopen(const char* name, unsigned flags, hid_t fapl);
herr_t H5Fflush(hid_t object_id, H5F_scope_t scope);
herr_t H5Fclose(hid_t file_id);

hid_t H5Gcreate2(hid_t loc, const char* name, hid_t lcpl, hid_t gcpl, hid_t gapl);
hid_t H5Gopen2(hid_t loc, const char* name, hid_t gapl);
herr_t H5Gclose(hid_t group_id);
htri_t H5Lexists(hid_t loc, const char* name, hid_t lapl);
/** @brief HDF5 stub: H5_index_t. */
typedef enum H5_index_t { H5_INDEX_UNKNOWN = -1, H5_INDEX_NAME = 0, H5_INDEX_CRT_ORDER = 1 } H5_index_t;
/** @brief HDF5 stub: H5_iter_order_t. */
typedef enum H5_iter_order_t { H5_ITER_UNKNOWN = -1, H5_ITER_INC = 0, H5_ITER_DEC = 1, H5_ITER_NATIVE = 2 } H5_iter_order_t;
ssize_t H5Lget_name_by_idx(hid_t loc, const char* group_name, H5_index_t idx_type, H5_iter_order_t order, hsize_t n,
                           char* name, size_t size, hid_t lapl);
herr_t H5Ldelete(hid_t loc, const char* name, hid_t lapl);

hid_t H5Dcreate2(hid_t loc, const char* name, hid_t type, hid_t space, hid_t lcpl, hid_t dcpl, hid_t dapl);
hid_t H5Dopen2(hid_t loc, const char* name, hid_t dapl);
herr_t H5Dclose(hid_t dset_id);
hid_t H5Dget_space(hid_t dset_id);
herr_t H5Dset_extent(hid_t dset_id, const hsize_t size[]);
herr_t H5Dwrite(hid_t dset_id, hid_t mem_type, hid_t mem_space, hid_t file_space, hid_t plist, const void* buf);
herr_t H5Dread(hid_t dset_id, hid_t mem_type, hid_t mem_space, hid_t file_space, hid_t plist, void* buf);

hid_t H5Screate_simple(int rank, const hsize_t dims[], const hsize_t maxdims[]);
herr_t H5Sclose(hid_t space_id);
int H5Sget_simple_extent_ndims(hid_t space_id);
int H5Sget_simple_extent_dims(hid_t space_id, hsize_t dims[], hsize_t maxdims[]);
herr_t H5Sselect_hyperslab(hid_t space_id, H5S_seloper_t op, const hsize_t start[], const hsize_t stride[],
                           const hsize_t count[], const hsize_t block[]);

hid_t H5Pcreate(hid_t cls_id);
herr_t H5Pclose(hid_t plist_id);
herr_t H5Pset_chunk(hid_t plist_id, int ndims, const hsize_t dim[]);
herr_t H5Pset_shuffle(hid_t plist_id);
herr_t H5Pset_deflate(hid_t plist_id, unsigned level);
herr_t H5Pset_fill_value(hid_t plist_id, hid_t type_id, const void* value);

hid_t H5Tcopy(hid_t type_id);
herr_t H5Tclose(hid_t type_id);
herr_t H5Tset_size(hid_t type_id, size_t size);
herr_t H5Tset_strpad(hid_t type_id, H5T_str_t strpad);

extern hid_t H5P_CLS_DATASET_CREATE_ID_g;
extern hid_t H5T_NATIVE_DOUBLE_g, H5T_NATIVE_UINT8_g, H5T_NATIVE_INT64_g, H5T_NATIVE_UINT32_g, H5T_NATIVE_UINT64_g, H5T_NATIVE_INT16_g;
extern hid_t H5T_IEEE_F64LE_g, H5T_STD_I64LE_g, H5T_STD_U32LE_g, H5T_STD_U64LE_g, H5T_STD_U8LE_g, H5T_STD_I16LE_g, H5T_C_S1_g;

#ifdef __cplusplus
}
#endif

#define H5OPEN H5open(),
#define H5P_DATASET_CREATE (H5OPEN H5P_CLS_DATASET_CREATE_ID_g)
#define H5T_NATIVE_DOUBLE (H5OPEN H5T_NATIVE_DOUBLE_g)
#define H5T_NATIVE_UINT8 (H5OPEN H5T_NATIVE_UINT8_g)
#define H5T_NATIVE_INT64 (H5OPEN H5T_NATIVE_INT64_g)
#define H5T_NATIVE_UINT32 (H5OPEN H5T_NATIVE_UINT32_g)
#define H5T_NATIVE_UINT64 (H5OPEN H5T_NATIVE_UINT64_g)
#define H5T_NATIVE_INT16 (H5OPEN H5T_NATIVE_INT16_g)
#define H5T_STD_I16LE (H5OPEN H5T_STD_I16LE_g)
#define H5T_IEEE_F64LE (H5OPEN H5T_IEEE_F64LE_g)
#define H5T_STD_I64LE (H5OPEN H5T_STD_I64LE_g)
#define H5T_STD_U32LE (H5OPEN H5T_STD_U32LE_g)
#define H5T_STD_U64LE (H5OPEN H5T_STD_U64LE_g)
#define H5T_STD_U8LE (H5OPEN H5T_STD_U8LE_g)
#define H5T_C_S1 (H5OPEN H5T_C_S1_g)

#define H5E_BEGIN_TRY { H5E_auto2_t paras_h5_saved_; void* paras_h5_data_; \
    H5Eget_auto2(H5E_DEFAULT, &paras_h5_saved_, &paras_h5_data_); H5Eset_auto2(H5E_DEFAULT, 0, 0);
#define H5E_END_TRY H5Eset_auto2(H5E_DEFAULT, paras_h5_saved_, paras_h5_data_); }

#endif
