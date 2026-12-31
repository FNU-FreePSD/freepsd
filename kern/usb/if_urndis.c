/*	$OpenBSD: if_urndis.c,v 1.75 2026/10/16 09:47:28 stsp Exp $ */

/*
 * Copyright (c) 2010 Jonathan Armani <armani@openbsd.org>
 * Copyright (c) 2010 Fabien Romano <fabien@openbsd.org>
 * Copyright (c) 2010 Michael Knudsen <mk@openbsd.org>
 * All rights reserved.
 *
 * Permission to use, copy, modify, and distribute this software for any
 * purpose with or without fee is hereby granted, provided that the above
 * copyright notice and this permission notice appear in all copies.
 *
 * THE SOFTWARE IS PROVIDED "AS IS" AND THE AUTHOR DISCLAIMS ALL WARRANTIES
 * WITH REGARD TO THIS SOFTWARE INCLUDING ALL IMPLIED WARRANTIES OF
 * MERCHANTABILITY AND FITNESS. IN NO EVENT SHALL THE AUTHOR BE LIABLE FOR
 * ANY SPECIAL, DIRECT, INDIRECT, OR CONSEQUENTIAL DAMAGES OR ANY DAMAGES
 * WHATSOEVER RESULTING FROM LOSS OF USE, DATA OR PROFITS, WHETHER IN AN
 * ACTION OF CONTRACT, NEGLIGENCE OR OTHER TORTIOUS ACTION, ARISING OUT OF
 * OR IN CONNECTION WITH THE USE OR PERFORMANCE OF THIS SOFTWARE.
 */


/* OpenProninx port of OpenBSD sys/dev/usb/if_urndis.c.
 * amd64 is little endian; the control and packet headers are on-wire LE. */
#include "defs.h"
#include "malloc.h"
#include "mutex.h"
#include "usbdi.h"
#include "net/if.h"
#include "rndis.h"

#define RNDIS_BUFSZ 0x4000
#define RNDIS_RESPONSE_LEN 1024
#define TX_COUNT 8
#define DEVNAME(sc) ((sc)->ifp.if_xname)
#define htole32(x) (x)
#define letoh32(x) (x)

struct urndis_softc {
  struct ifnet ifp;
  struct usb_device *sc_udev;
  int sc_ifaceno_ctl;
  uint32_t sc_lim_pktsz;
  struct usb_pipe in, out;
  struct mutex lock;
  unsigned head, tail;
  int active;
  struct {
    uint len;
    uchar frame[ETHER_MAX_LEN];
  } tx[TX_COUNT];
};

static int urndis_ctrl_send(struct urndis_softc *sc, void *buf, size_t len)
{
  return usbd_do_request(sc->sc_udev, UT_WRITE_CLASS_INTERFACE, UR_GET_STATUS,
      0, sc->sc_ifaceno_ctl, len, buf) < 0 ? -1 : 0;
}

static struct rndis_comp_hdr *
urndis_ctrl_recv(struct urndis_softc *sc, uint32_t expected, size_t minlen)
{
  struct rndis_comp_hdr *hdr = malloc(RNDIS_RESPONSE_LEN, M_TEMP, M_WAITOK | M_CANFAIL);
  if (!hdr) return NULL;
  for (int tries = 0; tries < 20; tries++) {
    int got = usbd_do_request(sc->sc_udev, UT_READ_CLASS_INTERFACE, UR_CLEAR_FEATURE,
        0, sc->sc_ifaceno_ctl, RNDIS_RESPONSE_LEN, hdr);
    if (got < 0) break;
    if (got <= 1) {
      usb_pause_ms(5);
      continue;
    }
    if ((size_t)got < sizeof(*hdr) || hdr->rm_len > (uint32_t)got ||
        hdr->rm_len < sizeof(*hdr)) break;
    if (hdr->rm_type == REMOTE_NDIS_INDICATE_STATUS_MSG) continue;
    if (hdr->rm_type == expected && hdr->rm_len >= minlen && hdr->rm_rid == 0)
      return hdr;
    break;
  }
  free(hdr, M_TEMP);
  return NULL;
}

static uint32_t
urndis_ctrl_handle_init(struct urndis_softc *sc,
    const struct rndis_comp_hdr *hdr)
{
	const struct rndis_init_comp	*msg;

	msg = (struct rndis_init_comp *) hdr;

	if (letoh32(msg->rm_status) != RNDIS_STATUS_SUCCESS) {
		printf("%s: init failed 0x%x\n",
		    DEVNAME(sc),
		    letoh32(msg->rm_status));

		return letoh32(msg->rm_status);
	}

	if (letoh32(msg->rm_devflags) != RNDIS_DF_CONNECTIONLESS) {
		printf("%s: wrong device type (current type: 0x%x)\n",
		    DEVNAME(sc),
		    letoh32(msg->rm_devflags));

		return RNDIS_STATUS_FAILURE;
	}

	if (letoh32(msg->rm_medium) != RNDIS_MEDIUM_802_3) {
		printf("%s: medium not 802.3 (current medium: 0x%x)\n",
		    DEVNAME(sc), letoh32(msg->rm_medium));

		return RNDIS_STATUS_FAILURE;
	}

	sc->sc_lim_pktsz = letoh32(msg->rm_pktmaxsz);

	return letoh32(msg->rm_status);
}

static uint32_t
urndis_ctrl_handle_query(struct urndis_softc *sc,
    const struct rndis_comp_hdr *hdr, void **buf, size_t *bufsz)
{
	const struct rndis_query_comp	*msg;

	msg = (struct rndis_query_comp *) hdr;

	if (buf && bufsz) {
		*buf = NULL;
		*bufsz = 0;
	}

	if (letoh32(msg->rm_status) != RNDIS_STATUS_SUCCESS) {
		printf("%s: query failed 0x%x\n",
		    DEVNAME(sc),
		    letoh32(msg->rm_status));

		return letoh32(msg->rm_status);
	}

	if (!msg->rm_infobuflen ||
	    letoh32(msg->rm_infobufoffset) < sizeof(*msg) - RNDIS_HEADER_OFFSET ||
	    (uint64_t)letoh32(msg->rm_infobuflen) + letoh32(msg->rm_infobufoffset) +
	    RNDIS_HEADER_OFFSET > letoh32(msg->rm_len)) {
		printf("%s: ctrl message error: invalid query info "
		    "len/offset/end_position(%u/%u/%zu) -> "
		    "go out of buffer limit %u\n",
		    DEVNAME(sc),
		    letoh32(msg->rm_infobuflen),
		    letoh32(msg->rm_infobufoffset),
		    letoh32(msg->rm_infobuflen) +
		    letoh32(msg->rm_infobufoffset) + RNDIS_HEADER_OFFSET,
		    letoh32(msg->rm_len));
		return RNDIS_STATUS_FAILURE;
	}

	if (buf && bufsz) {
		*buf = malloc(letoh32(msg->rm_infobuflen),
		    M_TEMP, M_WAITOK | M_CANFAIL);
		if (*buf == NULL) {
			printf("%s: out of memory\n", DEVNAME(sc));
			return RNDIS_STATUS_FAILURE;
		} else {
			char *p;
			*bufsz = letoh32(msg->rm_infobuflen);

			p = (char *)&msg->rm_rid;
			p += letoh32(msg->rm_infobufoffset);
			memmove(*buf, p, letoh32(msg->rm_infobuflen));
		}
	}

	return letoh32(msg->rm_status);
}

static uint32_t
urndis_ctrl_handle(struct urndis_softc *sc, struct rndis_comp_hdr *hdr,
    void **buf, size_t *bufsz)
{
	uint32_t rval;

	if (buf && bufsz) {
		*buf = NULL;
		*bufsz = 0;
	}

	switch (letoh32(hdr->rm_type)) {
		case REMOTE_NDIS_INITIALIZE_CMPLT:
			rval = urndis_ctrl_handle_init(sc, hdr);
			break;

		case REMOTE_NDIS_QUERY_CMPLT:
			rval = urndis_ctrl_handle_query(sc, hdr, buf, bufsz);
			break;

		case REMOTE_NDIS_SET_CMPLT:
			rval = letoh32(hdr->rm_status);
			break;

		default:
			printf("%s: ctrl message error: unknown event 0x%x\n",
			    DEVNAME(sc), letoh32(hdr->rm_type));
			rval = RNDIS_STATUS_FAILURE;
	}

	free(hdr, M_TEMP);

	return rval;
}
static uint32_t
urndis_ctrl_init(struct urndis_softc *sc)
{
	struct rndis_init_req	*msg;
	uint32_t		 rval;
	struct rndis_comp_hdr	*hdr;

	msg = malloc(sizeof(*msg), M_TEMP, M_WAITOK | M_CANFAIL);
	if (msg == NULL) {
		printf("%s: out of memory\n", DEVNAME(sc));
		return RNDIS_STATUS_FAILURE;
	}

	msg->rm_type = htole32(REMOTE_NDIS_INITIALIZE_MSG);
	msg->rm_len = htole32(sizeof(*msg));
	msg->rm_rid = htole32(0);
	msg->rm_ver_major = htole32(1);
	msg->rm_ver_minor = htole32(1);
	msg->rm_max_xfersz = htole32(RNDIS_BUFSZ);

	rval = urndis_ctrl_send(sc, msg, sizeof(*msg));
	free(msg, M_TEMP);

	if (rval != RNDIS_STATUS_SUCCESS) {
		printf("%s: init failed\n", DEVNAME(sc));
		return rval;
	}

	if ((hdr = urndis_ctrl_recv(sc, REMOTE_NDIS_INITIALIZE_CMPLT, sizeof(struct rndis_init_comp))) == NULL) {
		printf("%s: unable to get init response\n", DEVNAME(sc));
		return RNDIS_STATUS_FAILURE;
	}
	rval = urndis_ctrl_handle(sc, hdr, NULL, NULL);

	return rval;
}

static uint32_t
urndis_ctrl_query(struct urndis_softc *sc, uint32_t oid,
    void *qbuf, size_t qlen,
    void **rbuf, size_t *rbufsz)
{
	struct rndis_query_req	*msg;
	uint32_t		 rval;
	struct rndis_comp_hdr	*hdr;

	msg = malloc(sizeof(*msg) + qlen, M_TEMP, M_WAITOK | M_CANFAIL);
	if (msg == NULL) {
		printf("%s: out of memory\n", DEVNAME(sc));
		return RNDIS_STATUS_FAILURE;
	}

	msg->rm_type = htole32(REMOTE_NDIS_QUERY_MSG);
	msg->rm_len = htole32(sizeof(*msg) + qlen);
	msg->rm_rid = 0; /* XXX */
	msg->rm_oid = htole32(oid);
	msg->rm_infobuflen = htole32(qlen);
	if (qlen != 0) {
		msg->rm_infobufoffset = htole32(20);
		memmove((char*)msg + sizeof(*msg), qbuf, qlen);
	} else
		msg->rm_infobufoffset = 0;
	msg->rm_devicevchdl = 0;

	rval = urndis_ctrl_send(sc, msg, sizeof(*msg));
	free(msg, M_TEMP);

	if (rval != RNDIS_STATUS_SUCCESS) {
		printf("%s: query failed\n", DEVNAME(sc));
		return rval;
	}

	if ((hdr = urndis_ctrl_recv(sc, REMOTE_NDIS_QUERY_CMPLT, sizeof(struct rndis_query_comp))) == NULL) {
		printf("%s: unable to get query response\n", DEVNAME(sc));
		return RNDIS_STATUS_FAILURE;
	}
	rval = urndis_ctrl_handle(sc, hdr, rbuf, rbufsz);

	return rval;
}

static uint32_t
urndis_ctrl_set(struct urndis_softc *sc, uint32_t oid, void *buf, size_t len)
{
	struct rndis_set_req	*msg;
	uint32_t		 rval;
	struct rndis_comp_hdr	*hdr;

	msg = malloc(sizeof(*msg) + len, M_TEMP, M_WAITOK | M_CANFAIL);
	if (msg == NULL) {
		printf("%s: out of memory\n", DEVNAME(sc));
		return RNDIS_STATUS_FAILURE;
	}

	msg->rm_type = htole32(REMOTE_NDIS_SET_MSG);
	msg->rm_len = htole32(sizeof(*msg) + len);
	msg->rm_rid = 0; /* XXX */
	msg->rm_oid = htole32(oid);
	msg->rm_infobuflen = htole32(len);
	if (len != 0) {
		msg->rm_infobufoffset = htole32(20);
		memmove((char*)msg + 28, buf, len);
	} else
		msg->rm_infobufoffset = 0;
	msg->rm_devicevchdl = 0;

	rval = urndis_ctrl_send(sc, msg, sizeof(*msg) + len);
	free(msg, M_TEMP);

	if (rval != RNDIS_STATUS_SUCCESS) {
		printf("%s: set failed\n", DEVNAME(sc));
		return rval;
	}

	if ((hdr = urndis_ctrl_recv(sc, REMOTE_NDIS_SET_CMPLT, sizeof(struct rndis_comp_hdr))) == NULL) {
		printf("%s: unable to get set response\n", DEVNAME(sc));
		return RNDIS_STATUS_FAILURE;
	}
	rval = urndis_ctrl_handle(sc, hdr, NULL, NULL);
	if (rval != RNDIS_STATUS_SUCCESS)
		printf("%s: set failed 0x%x\n", DEVNAME(sc), rval);

	return rval;
}

/* lwIP may transmit under its lock. Only the USB service thread sleeps
 * waiting for bulk OUT, serialized with detach by the USB tree lock. */
static int urndis_start(struct ifnet *ifp, const void *frame, uint len)
{
  struct urndis_softc *sc = ifp->if_softc;
  mtx_enter(&sc->lock);
  if (!sc->active || sc->tail - sc->head == TX_COUNT || len > ETHER_MAX_LEN) {
    mtx_leave(&sc->lock);
    return -1;
  }
  unsigned i = sc->tail++ % TX_COUNT;
  memmove(sc->tx[i].frame, frame, len);
  sc->tx[i].len = len;
  mtx_leave(&sc->lock);
  usbd_needs_service();
  return 0;
}

static int urndis_encap(struct urndis_softc *sc, const void *frame, uint len)
{
  struct rndis_packet_msg *msg = (void *)sc->out.buf;
  unsigned total = sizeof(*msg) + len;
  if (total + 1 > (unsigned)sc->out.buflen || total > sc->sc_lim_pktsz)
    return -1;
	memset(msg, 0, sizeof(*msg));
	msg->rm_type = htole32(REMOTE_NDIS_PACKET_MSG);
	msg->rm_len = htole32(sizeof(*msg) + len);

	msg->rm_dataoffset = htole32(RNDIS_DATA_OFFSET);
	msg->rm_datalen = htole32(len);
  memmove(msg + 1, frame, len);
  /* A single trailing byte terminates a full USB packet. */
  if (total % sc->out.maxp == 0) sc->out.buf[total++] = 0;
  return usbd_bulk_transfer(&sc->out, NULL, total, 1000) == (int)total ? 0 : -1;
}

static void urndis_service(struct usb_device *dev, void *arg)
{
  struct urndis_softc *sc = arg;
  for (int n = 0; n < TX_COUNT && !dev->gone; n++) {
    mtx_enter(&sc->lock);
    unsigned i = sc->head % TX_COUNT;
    int empty = sc->head == sc->tail;
    mtx_leave(&sc->lock);
    if (empty) break;
    if (urndis_encap(sc, sc->tx[i].frame, sc->tx[i].len) < 0)
      __atomic_fetch_add(&sc->ifp.if_oerrors, 1, __ATOMIC_RELAXED);
    mtx_enter(&sc->lock);
    sc->head++;
    mtx_leave(&sc->lock);
  }
}

static void urndis_decap(struct urndis_softc *sc, const uchar *data, uint32_t len)
{
  while (len > 1) {
    struct rndis_packet_msg packet;
    const struct rndis_packet_msg *msg = &packet;
    if (len < sizeof(*msg)) break;
    memmove(&packet, data, sizeof(packet));
		if (letoh32(msg->rm_type) != REMOTE_NDIS_PACKET_MSG) {
			printf("%s: urndis_decap invalid type 0x%x != 0x%x\n",
			    DEVNAME(sc),
			    letoh32(msg->rm_type),
			    REMOTE_NDIS_PACKET_MSG);
			break;
		}
		if (letoh32(msg->rm_len) < sizeof(*msg)) {
			printf("%s: urndis_decap invalid msg len %u < %zu\n",
			    DEVNAME(sc),
			    letoh32(msg->rm_len),
			    sizeof(*msg));
			break;
		}
		if (letoh32(msg->rm_len) > len) {
			printf("%s: urndis_decap invalid msg len %u > buffer "
			    "len %u\n",
			    DEVNAME(sc),
			    letoh32(msg->rm_len),
			    len);
			break;
		}
    if (msg->rm_dataoffset < RNDIS_DATA_OFFSET ||
        (uint64_t)msg->rm_dataoffset + msg->rm_datalen + RNDIS_HEADER_OFFSET > msg->rm_len)
      break;
    if_input(&sc->ifp, data + RNDIS_HEADER_OFFSET + msg->rm_dataoffset, msg->rm_datalen);
    data += msg->rm_len;
    len -= msg->rm_len;
  }
  if (len > 1) __atomic_fetch_add(&sc->ifp.if_iqdrops, 1, __ATOMIC_RELAXED);
}

static void urndis_rxeof(struct usb_pipe *pipe, void *arg, int status, int len)
{
  if ((status == USBD_NORMAL || status == USBD_SHORT) && len > 0 && len <= pipe->xfer_len)
    urndis_decap(arg, pipe->buf, len);
}

static int urndis_match(struct usb_attach_arg *uaa)
{
  static const uint8_t classes[][3] = {
    {2, 2, 0xff}, {0xe0, 1, 3}, {0xef, 1, 1}, {0xef, 4, 1}
  };
  if (!uaa->idesc) return 0;
  for (unsigned i = 0; i < nitems(classes); i++)
    if (uaa->class_code == classes[i][0] && uaa->subclass == classes[i][1] &&
        uaa->proto == classes[i][2]) return USB_MATCH_IFACE_CLASS;
  return 0;
}

/* ifnet entries are permanent in OpenProninx. Reuse an offline interface
 * for the same MAC, without ever retaining a detached USB device pointer. */
static struct urndis_softc *units[USB_MAX_INTERFACES];

static void urndis_detach(struct usb_device *dev __unused, void *arg)
{
  struct urndis_softc *sc = arg;
  mtx_enter(&sc->lock);
  sc->active = 0;
  sc->head = sc->tail = 0;
  mtx_leave(&sc->lock);
  if_link_state_change(&sc->ifp, LINK_STATE_DOWN, 0);
  usbd_close_pipe(&sc->in);
  usbd_close_pipe(&sc->out);
  sc->in.dev = sc->out.dev = sc->sc_udev = NULL;
}

static int urndis_attach(struct usb_attach_arg *uaa)
{
  struct usb_device *dev = uaa->dev;
  const struct usb_endpoint_descriptor *in = NULL, *out = NULL;
  int data = uaa->iface + 1;
  for (int i = 0;; i++) {
    const uint8_t *d = usbd_find_alt_class_desc(dev, uaa->iface, 0, UDESC_CS_INTERFACE, i);
    if (!d) break;
    if (d[0] >= 5 && d[2] == 6 && d[3] == uaa->iface) data = d[4];
  }
  for (int alt = 0; alt <= 255; alt++) {
    const struct usb_interface_descriptor *id = usbd_find_altiface(dev, data, alt);
    if (!id || id->bInterfaceClass != 10) continue;
    in = out = NULL;
    for (int i = 0; i < id->bNumEndpoints; i++) {
      const struct usb_endpoint_descriptor *ed = usbd_find_alt_endpoint(dev, data, alt, i);
      if (!ed || UE_GET_XFERTYPE(ed->bmAttributes) != UE_BULK) continue;
      if (UE_GET_DIR(ed->bEndpointAddress)) in = ed;
      else out = ed;
    }
    if (in && out) {
      if (alt && usbd_set_interface(dev, data, alt) < 0) return -1;
      break;
    }
  }
  if (!in || !out) return -1;
  unsigned unit;
  for (unit = 0; unit < nitems(units) && units[unit]; unit++) {}
  struct urndis_softc *sc = malloc(sizeof(*sc), M_DEVBUF, M_WAITOK | M_ZERO);
  sc->sc_udev = dev;
  sc->sc_ifaceno_ctl = uaa->iface;
  snprintf(DEVNAME(sc), IFNAMSIZ, "urndis%u", unit);
  void *buf = NULL;
  size_t bufsz = 0;
  if (urndis_ctrl_init(sc) != RNDIS_STATUS_SUCCESS ||
      urndis_ctrl_query(sc, OID_802_3_PERMANENT_ADDRESS, NULL, 0,
                        &buf, &bufsz) != RNDIS_STATUS_SUCCESS || bufsz != ETHER_ADDR_LEN)
    goto fail;
  memmove(sc->ifp.if_lladdr, buf, bufsz);
  free(buf, M_TEMP);
  buf = NULL;
  uint32_t filter = htole32(NDIS_PACKET_TYPE_DIRECTED | NDIS_PACKET_TYPE_BROADCAST |
                           NDIS_PACKET_TYPE_ALL_MULTICAST);
  if (urndis_ctrl_set(sc, OID_GEN_CURRENT_PACKET_FILTER, &filter, sizeof(filter)) !=
      RNDIS_STATUS_SUCCESS) goto fail;

  for (unsigned i = 0; i < unit; i++) {
    struct urndis_softc *old = units[i];
    if (!old->sc_udev && !memcmp(old->ifp.if_lladdr, sc->ifp.if_lladdr, ETHER_ADDR_LEN)) {
      old->sc_lim_pktsz = sc->sc_lim_pktsz;
      old->sc_ifaceno_ctl = sc->sc_ifaceno_ctl;
      old->sc_udev = dev;
      free(sc, M_DEVBUF);
      sc = old;
      unit = i;
      break;
    }
  }
  if (unit == nitems(units)) goto fail;
  if (!units[unit]) {
    mtx_init(&sc->lock, "urndis");
    sc->ifp.if_softc = sc;
    sc->ifp.if_transmit = urndis_start;
    sc->ifp.if_mtu = ETHERMTU;
    sc->ifp.if_link_state = LINK_STATE_DOWN;
  }
  if (usbd_open_pipe(dev, in, &sc->in) < 0 ||
      usbd_open_pipe(dev, out, &sc->out) < 0 ||
      usbd_start_pipe(&sc->in, RNDIS_BUFSZ, urndis_rxeof, sc) < 0)
    goto fail;
  uaa->softc = sc;
  if (!units[unit]) {
    units[unit] = sc;
    if_attach(&sc->ifp);
  }
  mtx_enter(&sc->lock);
  sc->active = 1;
  mtx_leave(&sc->lock);
  if_link_state_change(&sc->ifp, LINK_STATE_UP, 0);
  return 0;
fail:
  if (buf) free(buf, M_TEMP);
  usbd_close_pipe(&sc->in);
  usbd_close_pipe(&sc->out);
  sc->in.dev = sc->out.dev = sc->sc_udev = NULL;
  if (unit == nitems(units) || !units[unit]) free(sc, M_DEVBUF);
  return -1;
}

void urndis_init(void)
{
  static const struct usb_driver driver = {
    .name = "urndis", .match = urndis_match, .attach = urndis_attach,
    .detach = urndis_detach, .service = urndis_service
  };
  usbd_register_driver(&driver);
}
