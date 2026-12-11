// Host-simulation stand-in for USB_Host_Library_SAMD's public API.
#pragma once
#include <Arduino.h>

#define USB_NAK_MAX_POWER 15
#define USB_NAK_NOWAIT 1
#define USB_ERRORFLOW 0x02
#define USB_ERRORTIMEOUT 0x04
#define USB_ERROR_DATATOGGLE 0x08
#define USB_ERROR_TRANSFER_TIMEOUT 0xFF
#define USB_DEV_CONFIG_ERROR_DEVICE_NOT_SUPPORTED 0xD1
#define USB_ERROR_CLASS_INSTANCE_ALREADY_IN_USE 0xD9
#define USB_ERROR_ADDRESS_NOT_FOUND_IN_POOL 0xD6
#define USB_ERROR_EPINFO_IS_NULL 0xD7
#define USB_ERROR_OUT_OF_ADDRESS_SPACE_IN_POOL 0xD4

#define USB_REQUEST_CLEAR_FEATURE 1
#define USB_FEATURE_ENDPOINT_HALT 0
#define USB_SETUP_HOST_TO_DEVICE 0x00
#define USB_SETUP_TYPE_STANDARD 0x00
#define USB_SETUP_TYPE_CLASS 0x20
#define USB_SETUP_RECIPIENT_INTERFACE 0x01
#define USB_SETUP_RECIPIENT_ENDPOINT 0x02
#define USB_TRANSFER_TYPE_BULK 0x02
#define USB_TRANSFER_TYPE_INTERRUPT 0x03
#define bmUSB_TRANSFER_TYPE 0x03
#define USB_CLASS_IMAGE 0x06
#define CP_MASK_COMPARE_CLASS 1
#define CP_MASK_COMPARE_SUBCLASS 2
#define CP_MASK_COMPARE_PROTOCOL 4

enum uhd_vbus_state_t { UHD_STATE_NO_VBUS = 0, UHD_STATE_DISCONNECTED = 1, UHD_STATE_CONNECTED = 2 };
uhd_vbus_state_t UHD_GetVBUSState();
#define USB_HOST_DTGL(p) 0

struct EpInfo {
  uint32_t epAddr;
  uint32_t maxPktSize;
  uint8_t bmAttribs;
  union {
    uint8_t epAttribs;
    struct {
      uint8_t bmSndToggle : 1;
      uint8_t bmRcvToggle : 1;
      uint8_t bmNakPower : 6;
    };
  };
};

#pragma pack(push, 1)
struct USB_DEVICE_DESCRIPTOR {
  uint8_t bLength, bDescriptorType;
  uint16_t bcdUSB;
  uint8_t bDeviceClass, bDeviceSubClass, bDeviceProtocol, bMaxPacketSize0;
  uint16_t idVendor, idProduct, bcdDevice;
  uint8_t iManufacturer, iProduct, iSerialNumber, bNumConfigurations;
};
struct USB_ENDPOINT_DESCRIPTOR {
  uint8_t bLength, bDescriptorType, bEndpointAddress, bmAttributes;
  uint16_t wMaxPacketSize;
  uint8_t bInterval;
};
#pragma pack(pop)

struct UsbDeviceDefinition {
  EpInfo *epinfo;
  uint32_t epcount;
  bool lowspeed;
};

class AddressPool {
 public:
  UsbDeviceDefinition *GetUsbDevicePtr(uint32_t addr);
  uint32_t AllocAddress(uint32_t parent, uint32_t is_hub = 0, uint32_t port = 0);
  void FreeAddress(uint32_t addr);

 private:
  UsbDeviceDefinition devs[2] = {};
  EpInfo ep0 = {};
  bool init = false;
};

class USBDeviceConfig {
 public:
  virtual uint32_t Init(uint32_t, uint32_t, uint32_t) { return 0; }
  virtual uint32_t Release() { return 0; }
  virtual uint32_t Poll() { return 0; }
  virtual uint32_t GetAddress() { return 0; }
  virtual ~USBDeviceConfig() {}
};

class UsbConfigXtracter {
 public:
  virtual void EndpointXtract(uint32_t, uint32_t, uint32_t, uint32_t, const USB_ENDPOINT_DESCRIPTOR *) {}
  virtual ~UsbConfigXtracter() {}
};

class USBReadParser {
 public:
  virtual ~USBReadParser() {}
};

struct SimParserBase : public USBReadParser {
  UsbConfigXtracter *x;
  uint8_t cls, sub, proto, mask;
};

template <const uint8_t C, const uint8_t S, const uint8_t P, const uint8_t M>
class ConfigDescParser : public SimParserBase {
 public:
  explicit ConfigDescParser(UsbConfigXtracter *xt) {
    x = xt;
    cls = C;
    sub = S;
    proto = P;
    mask = M;
  }
};

class USBHost {
 public:
  uint32_t Init();
  void Task();
  uint32_t RegisterDeviceClass(USBDeviceConfig *d) {
    dev = d;
    return 0;
  }
  AddressPool &GetAddressPool() { return pool; }
  uint32_t setEpInfoEntry(uint32_t addr, uint32_t epcount, EpInfo *eps);
  uint32_t getDevDescr(uint32_t addr, uint32_t ep, uint32_t nbytes, uint8_t *data);
  uint32_t getConfDescr(uint32_t addr, uint32_t ep, uint32_t conf, USBReadParser *p);
  uint32_t setAddr(uint32_t oldaddr, uint32_t ep, uint32_t newaddr);
  uint32_t setConf(uint32_t addr, uint32_t ep, uint32_t conf);
  uint32_t ctrlReq(uint32_t addr, uint32_t ep, uint8_t bmReqType, uint8_t bRequest, uint8_t wValLo,
                   uint8_t wValHi, uint16_t wInd, uint16_t total, uint32_t nbytes, uint8_t *data,
                   USBReadParser *p);
  uint32_t inTransfer(uint32_t addr, uint32_t ep, uint16_t *nbytesptr, uint8_t *data, uint8_t bInterval = 0);
  uint32_t outTransfer(uint32_t addr, uint32_t ep, uint32_t nbytes, uint8_t *data);

  USBDeviceConfig *dev = nullptr;

 private:
  AddressPool pool;
};
