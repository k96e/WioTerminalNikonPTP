// PTP (PIMA 15740 / ISO 15740) and Nikon vendor-extension codes.
// Nikon codes cross-checked against libgphoto2 camlibs/ptp2/ptp.h.
#pragma once
#include <stdint.h>

// ---- USB still-image class (PTP over USB) ----
#define PTP_USB_CLASS            0x06
#define PTP_USB_SUBCLASS         0x01
#define PTP_USB_PROTOCOL         0x01
#define PTP_REQ_CANCEL           0x64
#define PTP_REQ_DEVICE_RESET     0x66
#define PTP_REQ_GET_DEVICE_STATUS 0x67

// ---- Container types ----
#define PTP_CT_COMMAND   1
#define PTP_CT_DATA      2
#define PTP_CT_RESPONSE  3
#define PTP_CT_EVENT     4
#define PTP_HDR_LEN      12

// ---- Standard operation codes ----
#define PTP_OC_GetDeviceInfo        0x1001
#define PTP_OC_OpenSession          0x1002
#define PTP_OC_CloseSession         0x1003
#define PTP_OC_GetStorageIDs        0x1004
#define PTP_OC_GetStorageInfo       0x1005
#define PTP_OC_GetObjectInfo        0x1008
#define PTP_OC_GetThumb             0x100A
#define PTP_OC_InitiateCapture      0x100E
#define PTP_OC_GetDevicePropDesc    0x1014
#define PTP_OC_GetDevicePropValue   0x1015
#define PTP_OC_SetDevicePropValue   0x1016

// ---- Nikon vendor operation codes ----
#define PTP_OC_NIKON_InitiateCaptureRecInSdram 0x90C0
#define PTP_OC_NIKON_AfDrive                   0x90C1
#define PTP_OC_NIKON_ChangeCameraMode          0x90C2
#define PTP_OC_NIKON_GetEvent                  0x90C7
#define PTP_OC_NIKON_DeviceReady               0x90C8
#define PTP_OC_NIKON_GetVendorPropCodes        0x90CA
#define PTP_OC_NIKON_AfCaptureSDRAM            0x90CB
#define PTP_OC_NIKON_InitiateCaptureRecInMedia 0x9207

// ---- Response codes ----
#define PTP_RC_Undefined                0x2000
#define PTP_RC_OK                       0x2001
#define PTP_RC_GeneralError             0x2002
#define PTP_RC_SessionNotOpen           0x2003
#define PTP_RC_OperationNotSupported    0x2005
#define PTP_RC_StoreFull                0x200C
#define PTP_RC_AccessDenied             0x200F
#define PTP_RC_DevicePropNotSupported   0x200A
#define PTP_RC_StoreNotAvailable        0x2013
#define PTP_RC_NoThumbnailPresent 0x2010
#define PTP_RC_DeviceBusy               0x2019
#define PTP_RC_InvalidDevicePropValue   0x201C
#define PTP_RC_ParameterNotSupported    0x2006
#define PTP_RC_SessionAlreadyOpened     0x201E
#define PTP_RC_NIKON_HardwareError      0xA001
#define PTP_RC_NIKON_OutOfFocus         0xA002
#define PTP_RC_NIKON_ChangeCameraModeFailed 0xA003
#define PTP_RC_NIKON_InvalidStatus      0xA004
#define PTP_RC_NIKON_SetPropertyNotSupported 0xA005
#define PTP_RC_NIKON_StoreError         0xA021
#define PTP_RC_NIKON_Bulb_Release_Busy  0xA200
#define PTP_RC_NIKON_Silent_Release_Busy 0xA201
#define PTP_RC_NIKON_Waiting_2ndRelease 0xA207

// Pseudo response codes produced by this driver (transport failures).
#define PTP_RC_X_USB_ERROR      0xF001
#define PTP_RC_X_TIMEOUT        0xF002
#define PTP_RC_X_PROTOCOL       0xF003
#define PTP_RC_X_NOT_READY      0xF004
#define PTP_RC_X_NO_IMAGE       0xF005  // released, but no new image was reported

// ---- Event codes ----
#define PTP_EC_ObjectAdded          0x4002
#define PTP_EC_StoreAdded           0x4004
#define PTP_EC_StoreRemoved         0x4005
#define PTP_EC_DevicePropChanged    0x4006
#define PTP_EC_DeviceInfoChanged    0x4008
#define PTP_EC_StoreFull            0x400A
#define PTP_EC_StorageInfoChanged   0x400C
#define PTP_EC_CaptureComplete      0x400D
#define PTP_EC_NIKON_ObjectAddedInSDRAM      0xC101
#define PTP_EC_NIKON_CaptureCompleteRecInSdram 0xC102

// ---- Object formats ----
#define PTP_OFC_Association  0x3001

// ---- Device property codes ----
#define PTP_DPC_BatteryLevel            0x5001
#define PTP_DPC_CompressionSetting      0x5004
#define PTP_DPC_WhiteBalance            0x5005
#define PTP_DPC_FNumber                 0x5007
#define PTP_DPC_FocusMode               0x500A
#define PTP_DPC_ExposureMeteringMode    0x500B
#define PTP_DPC_ExposureTime            0x500D
#define PTP_DPC_ExposureProgramMode     0x500E
#define PTP_DPC_ExposureIndex           0x500F
#define PTP_DPC_ExposureBiasCompensation 0x5010
#define PTP_DPC_StillCaptureMode        0x5013
#define PTP_DPC_NIKON_ExposureTime      0xD100   // numerator<<16 | denominator
#define PTP_DPC_NIKON_ISO_Auto          0xD16A
#define PTP_DPC_NIKON_ExposureRemaining 0xD1F1

// ---- Data type codes ----
#define PTP_DTC_UNDEF   0x0000
#define PTP_DTC_INT8    0x0001
#define PTP_DTC_UINT8   0x0002
#define PTP_DTC_INT16   0x0003
#define PTP_DTC_UINT16  0x0004
#define PTP_DTC_INT32   0x0005
#define PTP_DTC_UINT32  0x0006
#define PTP_DTC_INT64   0x0007
#define PTP_DTC_UINT64  0x0008
#define PTP_DTC_INT128  0x0009
#define PTP_DTC_UINT128 0x000A
#define PTP_DTC_ARRAY_MASK 0x4000
#define PTP_DTC_STR     0xFFFF

// ---- Form flags ----
#define PTP_DPFF_None        0x00
#define PTP_DPFF_Range       0x01
#define PTP_DPFF_Enumeration 0x02

#define PTP_VENDOR_NIKON 0x0000000A
#define USB_VID_NIKON    0x04B0
