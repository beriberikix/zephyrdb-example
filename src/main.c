#include <zephyr/device.h>
#include <zephyr/drivers/flash.h>
#include <zephyr/kernel.h>
#include <zephyr/kvss/zms.h>
#include <zephyr/storage/flash_map.h>
#include <zephyr/sys/printk.h>

#include <errno.h>
#include <inttypes.h>
#include <string.h>

#include "zephyrdb.h"
#include "zephyrdb_eventing_zbus.h"

#define ZDB_ZMS_PARTITION storage_partition
#define ZDB_ZMS_PARTITION_DEVICE PARTITION_DEVICE(ZDB_ZMS_PARTITION)
#define ZDB_ZMS_PARTITION_OFFSET PARTITION_OFFSET(ZDB_ZMS_PARTITION)

static struct zms_fs g_zms;

static const char *kv_event_type_str(zdb_event_type_t type);
static const char *ts_event_type_str(zdb_ts_event_type_t type);
static const char *doc_event_type_str(zdb_doc_event_type_t type);
static const char *core_event_type_str(zdb_core_event_type_t type);

static void kv_listener_notify(const zdb_kv_event_t *event, void *user_ctx)
{
	ARG_UNUSED(user_ctx);
	if (event == NULL) {
		return;
	}

	printk("listener[kv]: type=%s ns=%s key=%s len=%u status=%d\n",
	       kv_event_type_str(event->type), event->namespace_name, event->key,
	       (unsigned int)event->value_len, (int)event->status);
}

static void ts_listener_notify(const zdb_ts_event_t *event, void *user_ctx)
{
	ARG_UNUSED(user_ctx);
	if (event == NULL) {
		return;
	}

	/* A flush covering several streams names none of them. */
	printk("listener[ts]: type=%s stream=%s status=%d\n",
	       ts_event_type_str(event->type),
	       (event->stream_name[0] != '\0') ? event->stream_name : "(all)",
	       (int)event->status);
}

static void doc_listener_notify(const zdb_doc_event_t *event, void *user_ctx)
{
	ARG_UNUSED(user_ctx);
	if (event == NULL) {
		return;
	}

	printk("listener[doc]: type=%s collection=%s doc=%s status=%d\n",
	       doc_event_type_str(event->type), event->collection_name,
	       event->document_id, (int)event->status);
}

static const zdb_event_listener_t g_kv_listeners[] = {
	{
		.notify = kv_listener_notify,
		.user_ctx = NULL,
	},
};

static const zdb_ts_event_listener_t g_ts_listeners[] = {
	{
		.notify = ts_listener_notify,
		.user_ctx = NULL,
	},
};

static const zdb_doc_event_listener_t g_doc_listeners[] = {
	{
		.notify = doc_listener_notify,
		.user_ctx = NULL,
	},
};

/*
 * Instance events are not tied to a key, stream or document. Health is the
 * interesting one on a device: it changes when stored data turns out to be
 * damaged, and without this you would only find out by polling zdb_health().
 */
static void core_listener_notify(const zdb_core_event_t *event, void *user_ctx)
{
	ARG_UNUSED(user_ctx);
	if (event == NULL) {
		return;
	}

	printk("listener[core]: type=%s health=%s prev=%s status=%d\n",
	       core_event_type_str(event->type), zdb_health_str(event->health),
	       zdb_health_str(event->prev_health), (int)event->status);
}

static const zdb_core_event_listener_t g_core_listeners[] = {
	{
		.notify = core_listener_notify,
		.user_ctx = NULL,
	},
};

/*
 * Product parameters seeded by zdb_init(). Keys already present keep their
 * stored value, so this both initializes a blank device and merges in entries
 * added by a later firmware version.
 */
static const uint32_t g_default_sample_hz = 100U;
static const char g_default_mode[] = "normal";

static const zdb_kv_default_t g_kv_defaults[] = {
	{
		.namespace_name = "cfg",
		.key = "sample_hz",
		.value = &g_default_sample_hz,
		.value_len = sizeof(g_default_sample_hz),
	},
	{
		.namespace_name = "cfg",
		.key = "mode",
		.value = g_default_mode,
		.value_len = sizeof(g_default_mode),
	},
};

static zdb_cfg_t g_cfg = {
	.kv_backend_fs = NULL,
	.lfs_mount_point = CONFIG_ZDB_LFS_MOUNT_POINT,
	.work_q = &k_sys_work_q,
	.kv_defaults = g_kv_defaults,
	.kv_default_count = ARRAY_SIZE(g_kv_defaults),
	.event_listeners = g_kv_listeners,
	.event_listener_count = ARRAY_SIZE(g_kv_listeners),
	.ts_event_listeners = g_ts_listeners,
	.ts_event_listener_count = ARRAY_SIZE(g_ts_listeners),
	.doc_event_listeners = g_doc_listeners,
	.doc_event_listener_count = ARRAY_SIZE(g_doc_listeners),
	.core_event_listeners = g_core_listeners,
	.core_event_listener_count = ARRAY_SIZE(g_core_listeners),
};

ZDB_DEFINE_STATIC(g_db, g_cfg);

static const char *kv_event_type_str(zdb_event_type_t type)
{
	switch (type) {
	case ZDB_EVENT_KV_SET:
		return "SET";
	case ZDB_EVENT_KV_DELETE:
		return "DELETE";
	case ZDB_EVENT_KV_INDEX_FULL:
		return "INDEX_FULL";
	default:
		return "UNKNOWN";
	}
}

static const char *ts_event_type_str(zdb_ts_event_type_t type)
{
	switch (type) {
	case ZDB_TS_EVENT_APPEND:
		return "APPEND";
	case ZDB_TS_EVENT_FLUSH:
		return "FLUSH";
	case ZDB_TS_EVENT_RECOVER:
		return "RECOVER";
	case ZDB_TS_EVENT_ROLLOVER:
		return "ROLLOVER";
	case ZDB_TS_EVENT_WATERMARK:
		return "WATERMARK";
	default:
		return "UNKNOWN";
	}
}

static const char *doc_event_type_str(zdb_doc_event_type_t type)
{
	switch (type) {
	case ZDB_DOC_EVENT_CREATE:
		return "CREATE";
	case ZDB_DOC_EVENT_SAVE:
		return "SAVE";
	case ZDB_DOC_EVENT_DELETE:
		return "DELETE";
	default:
		return "UNKNOWN";
	}
}

static const char *core_event_type_str(zdb_core_event_type_t type)
{
	switch (type) {
	case ZDB_CORE_EVENT_INIT:
		return "INIT";
	case ZDB_CORE_EVENT_DEINIT:
		return "DEINIT";
	case ZDB_CORE_EVENT_HEALTH:
		return "HEALTH";
	default:
		return "UNKNOWN";
	}
}

static int init_zms(struct zms_fs *fs)
{
	struct flash_pages_info info;
	int rc;

	fs->flash_device = ZDB_ZMS_PARTITION_DEVICE;
	if (!device_is_ready(fs->flash_device)) {
		printk("kitchen_sink: storage device not ready\n");
		return -ENODEV;
	}

	fs->offset = ZDB_ZMS_PARTITION_OFFSET;
	rc = flash_get_page_info_by_offs(fs->flash_device, fs->offset, &info);
	if (rc != 0) {
		printk("kitchen_sink: flash page info failed rc=%d\n", rc);
		return rc;
	}

	fs->sector_size = info.size;
	fs->sector_count = 3U;

	rc = zms_mount(fs);
	if (rc != 0) {
		printk("kitchen_sink: zms mount failed rc=%d\n", rc);
		return rc;
	}

	return 0;
}

/* zbus channels hold only the latest published value (not a queue),
 * so we do a single read to print the most recent event. */
static void print_latest_kv_event(void)
{
	zdb_kv_event_t event;
	if (zbus_chan_read(&zdb_kv_event_chan, &event, K_NO_WAIT) == 0) {
		printk("zbus[kv]: type=%s ns=%s key=%s len=%u status=%d ts=%" PRIu64 "\n",
		       kv_event_type_str(event.type), event.namespace_name, event.key,
		       (unsigned int)event.value_len, (int)event.status, event.timestamp_ms);
	}
}

static void print_latest_ts_event(const char *label)
{
	zdb_ts_event_t event;

	if (zbus_chan_read(&zdb_ts_event_chan, &event, K_NO_WAIT) == 0) {
		printk("zbus[ts]: %s type=%s stream=%s status=%d ts=%" PRIu64 "\n",
		       label, ts_event_type_str(event.type),
		       event.stream_name,
		       (int)event.status, event.timestamp_ms);
	}
}

static void print_latest_doc_event(const char *label)
{
	zdb_doc_event_t event;

	if (zbus_chan_read(&zdb_doc_event_chan, &event, K_NO_WAIT) == 0) {
		printk("zbus[doc]: %s type=%s collection=%s doc=%s status=%d ts=%" PRIu64 "\n",
		       label, doc_event_type_str(event.type),
		       event.collection_name,
		       event.document_id,
		       (int)event.status, event.timestamp_ms);
	}
}

static void print_health_and_stats(const char *label)
{
	zdb_health_t health;
	zdb_ts_stats_t stats;
	zdb_ts_stats_export_t exported;
	zdb_status_t rc;

	health = zdb_health(&g_db);
	zdb_ts_stats_get(&g_db, &stats);

	printk("%s: health=%s recover_runs=%u recover_failures=%u crc_failures=%u corrupt=%u\n",
	       label, zdb_health_str(health), (unsigned int)stats.recover_runs,
	       (unsigned int)stats.recover_failures, (unsigned int)stats.crc_failures,
	       (unsigned int)stats.corrupt_records);

	rc = zdb_ts_stats_export(&g_db, &exported);
	if (rc == ZDB_OK) {
		rc = zdb_ts_stats_export_validate(&exported);
		printk("%s: stats_export validate rc=%d\n", label, (int)rc);
	}
}

static zdb_status_t run_kv_demo(void)
{
	zdb_status_t rc;
	zdb_kv_t kv;
	zdb_kv_iter_t iter;
	uint32_t boot_count = 3U;
	uint32_t read_u32 = 0U;
	char mode[] = "normal";
	size_t out_len = 0U;
	char key_buf[CONFIG_ZDB_MAX_KEY_LEN + 1];
	uint8_t value_buf[64];
	size_t key_len = 0U;
	size_t value_len = 0U;

	rc = zdb_kv_open(&g_db, "demo", &kv);
	if (rc != ZDB_OK) {
		printk("kv: open failed rc=%d\n", (int)rc);
		return rc;
	}

	rc = zdb_kv_set(&kv, "boot_count", &boot_count, sizeof(boot_count));
	if (rc != ZDB_OK) {
		printk("kv: set boot_count failed rc=%d\n", (int)rc);
		goto out_close;
	}

	rc = zdb_kv_set(&kv, "mode", mode, sizeof(mode));
	if (rc != ZDB_OK) {
		printk("kv: set mode failed rc=%d\n", (int)rc);
		goto out_close;
	}

	rc = zdb_kv_get(&kv, "boot_count", &read_u32, sizeof(read_u32), &out_len);
	if ((rc == ZDB_OK) && (out_len == sizeof(read_u32))) {
		printk("kv: boot_count=%u\n", (unsigned int)read_u32);
	} else {
		printk("kv: get boot_count failed rc=%d len=%u\n", (int)rc, (unsigned int)out_len);
	}

	rc = zdb_kv_iter_open(&kv, &iter);
	if (rc == ZDB_OK) {
		printk("kv: iterating keys\n");
		while (1) {
			rc = zdb_kv_iter_next(&iter, key_buf, sizeof(key_buf), &key_len, value_buf,
					      sizeof(value_buf), &value_len);
			if (rc == ZDB_ERR_NOT_FOUND) {
				break;
			}
			if (rc != ZDB_OK) {
				printk("kv: iter_next failed rc=%d\n", (int)rc);
				break;
			}
			printk("kv: key=%s value_len=%u\n", key_buf, (unsigned int)value_len);
		}
		(void)zdb_kv_iter_close(&iter);
		rc = ZDB_OK;
	}

	rc = zdb_kv_delete(&kv, "mode");
	if (rc != ZDB_OK) {
		printk("kv: delete mode failed rc=%d\n", (int)rc);
		goto out_close;
	}

	rc = zdb_kv_get(&kv, "mode", value_buf, sizeof(value_buf), &value_len);
	if (rc == ZDB_ERR_NOT_FOUND) {
		printk("kv: delete verified for mode\n");
		rc = ZDB_OK;
	}

out_close:
	(void)zdb_kv_close(&kv);
	print_latest_kv_event();
	return rc;
}

/*
 * Product parameters: seeded by zdb_init() from g_kv_defaults, changed at
 * runtime, then put back with a factory reset.
 *
 * These live in their own namespace because zdb_kv_reset_namespace() clears
 * every key in the namespace it is given — pointing it at working data would
 * take that with it.
 */
static zdb_status_t run_settings_demo(void)
{
	zdb_status_t rc;
	zdb_kv_t kv;
	char mode[16];
	uint32_t sample_hz = 0U;
	size_t out_len = 0U;

	rc = zdb_kv_open(&g_db, "cfg", &kv);
	if (rc != ZDB_OK) {
		printk("cfg: open failed rc=%d\n", (int)rc);
		return rc;
	}

	/* Present because zdb_init() applied the defaults table. */
	rc = zdb_kv_get_str(&kv, "mode", mode, sizeof(mode), &out_len);
	if (rc != ZDB_OK) {
		printk("cfg: reading seeded mode failed rc=%d\n", (int)rc);
		goto out_close;
	}

	rc = zdb_kv_get(&kv, "sample_hz", &sample_hz, sizeof(sample_hz), &out_len);
	if (rc != ZDB_OK) {
		printk("cfg: reading seeded sample_hz failed rc=%d\n", (int)rc);
		goto out_close;
	}
	printk("cfg: defaults seeded mode=%s sample_hz=%u\n", mode,
	       (unsigned int)sample_hz);

	/* Something the device changes at runtime. */
	rc = zdb_kv_set_str(&kv, "mode", "verbose");
	if (rc != ZDB_OK) {
		printk("cfg: set mode failed rc=%d\n", (int)rc);
		goto out_close;
	}

	rc = zdb_kv_get_str(&kv, "mode", mode, sizeof(mode), &out_len);
	if (rc != ZDB_OK) {
		printk("cfg: re-reading mode failed rc=%d\n", (int)rc);
		goto out_close;
	}
	printk("cfg: mode changed to %s\n", mode);

	/* Factory reset: clear the namespace, then re-apply the defaults. */
	rc = zdb_kv_reset_namespace(&kv);
	if (rc != ZDB_OK) {
		printk("cfg: reset failed rc=%d\n", (int)rc);
		goto out_close;
	}

	rc = zdb_kv_get_str(&kv, "mode", mode, sizeof(mode), &out_len);
	if (rc != ZDB_OK) {
		printk("cfg: reading mode after reset failed rc=%d\n", (int)rc);
		goto out_close;
	}
	printk("cfg: factory reset restored mode=%s\n", mode);

out_close:
	(void)zdb_kv_close(&kv);
	return rc;
}

/*
 * Hand out a timestamp range that does not collide with earlier runs.
 *
 * The stream survives a restart but uptime does not, so the next base is kept
 * in KV alongside the other working data. Falls back to a fixed origin if the
 * key cannot be read, which is what happens on a blank device.
 */
static uint64_t next_ts_base(size_t sample_count)
{
	zdb_kv_t kv;
	uint64_t base = 1000U;
	uint64_t next;
	size_t out_len = 0U;

	if (zdb_kv_open(&g_db, "demo", &kv) != ZDB_OK) {
		return base;
	}

	(void)zdb_kv_get(&kv, "ts_base", &base, sizeof(base), &out_len);

	next = base + sample_count;
	(void)zdb_kv_set(&kv, "ts_base", &next, sizeof(next));
	(void)zdb_kv_close(&kv);

	return base;
}

static zdb_status_t run_ts_demo(void)
{
	zdb_status_t rc;
	zdb_ts_t stream;
	zdb_ts_agg_result_t agg;
	/*
	 * Timestamps continue where the last run stopped, and every query is
	 * windowed to this run's range, so results do not depend on samples
	 * left behind earlier — the stream outlives a restart.
	 *
	 * A device with no real-time clock has this problem for real: uptime
	 * restarts at zero every boot, so timestamps would overlap. Keeping the
	 * next base in KV is the usual answer.
	 */
	const size_t sample_count = 5U;
	const uint64_t base_ms = next_ts_base(sample_count);
	zdb_ts_window_t window = {
		.from_ts_ms = base_ms,
		.to_ts_ms = base_ms + (sample_count - 1U),
	};

	rc = zdb_ts_open(&g_db, "metrics", &stream);
	if (rc != ZDB_OK) {
		printk("ts: open failed rc=%d (check LittleFS mount at %s)\n",
		       (int)rc, CONFIG_ZDB_LFS_MOUNT_POINT);
		return rc;
	}

	for (size_t i = 0U; i < sample_count; i++) {
		zdb_ts_sample_i64_t sample = {
			.ts_ms = base_ms + i,
			.value = (int64_t)(100 + i),
		};

		rc = zdb_ts_append_i64(&stream, &sample);
		if (rc != ZDB_OK) {
			printk("ts: append %u failed rc=%d\n", (unsigned int)i, (int)rc);
			(void)zdb_ts_close(&stream);
			return rc;
		}
	}
	print_latest_ts_event("after append");

	rc = zdb_ts_flush_sync(&stream, K_SECONDS(2));
	if (rc != ZDB_OK) {
		printk("ts: flush failed rc=%d\n", (int)rc);
		(void)zdb_ts_close(&stream);
		return rc;
	}
	print_latest_ts_event("after flush");

	rc = zdb_ts_query_aggregate(&stream, window, ZDB_TS_AGG_AVG, &agg);
	if (rc == ZDB_OK) {
		int64_t avg_milli = (int64_t)(agg.value * 1000.0);
		const char *avg_sign = "";
		uint64_t avg_whole;
		uint64_t avg_frac;

		if (avg_milli < 0) {
			avg_sign = "-";
			avg_milli = -avg_milli;
		}

		avg_whole = (uint64_t)avg_milli / 1000U;
		avg_frac = (uint64_t)avg_milli % 1000U;

		printk("ts: avg=%s%" PRIu64 ".%03" PRIu64 " points=%u\n",
		       avg_sign, avg_whole, avg_frac, (unsigned int)agg.points);
	} else {
		printk("ts: aggregate query rc=%d\n", (int)rc);
	}

	/*
	 * Newest-first walk: useful for "what happened most recently" without
	 * reading the whole stream.
	 */
	{
		zdb_cursor_t cursor;
		zdb_bytes_t record;

		rc = zdb_ts_cursor_open_desc(&stream, window, NULL, NULL, &cursor);
		if (rc == ZDB_OK) {
			if (zdb_cursor_next(&cursor, &record) == ZDB_OK) {
				printk("ts: reverse cursor returned newest first\n");
			} else {
				printk("ts: reverse cursor found no records\n");
			}
			(void)zdb_cursor_close(&cursor);
		} else {
			printk("ts: reverse cursor rc=%d\n", (int)rc);
		}
	}

	/*
	 * Consumed watermark: a forwarder records how far it got, so a restart
	 * picks up where it stopped instead of resending everything. Here two
	 * of the five samples are treated as still unsent.
	 */
	{
		const uint64_t processed_through = base_ms + 2U;
		uint64_t mark = 0U;
		zdb_ts_window_t pending = window;
		zdb_cursor_t cursor;
		zdb_ts_sample_i64_t sample;
		unsigned int remaining = 0U;

		rc = zdb_ts_watermark_set(&stream, processed_through);
		if (rc != ZDB_OK) {
			printk("ts: watermark set rc=%d\n", (int)rc);
			goto out_close;
		}

		rc = zdb_ts_watermark_get(&stream, &mark);
		if (rc != ZDB_OK) {
			printk("ts: watermark get rc=%d\n", (int)rc);
			goto out_close;
		}

		pending.from_ts_ms = mark + 1U;
		rc = zdb_ts_cursor_open(&stream, pending, NULL, NULL, &cursor);
		if (rc != ZDB_OK) {
			printk("ts: resume cursor rc=%d\n", (int)rc);
			goto out_close;
		}

		/*
		 * Decode through the typed accessor rather than reading raw
		 * record bytes: the on-disk record layout depends on build
		 * options such as CONFIG_ZDB_TS_DELTA_ENCODING.
		 */
		while (zdb_ts_cursor_next_sample(&cursor, &sample) == ZDB_OK) {
			remaining++;
		}
		(void)zdb_cursor_close(&cursor);

		printk("ts: resumed from watermark, %u samples still unsent\n", remaining);
	}

out_close:
	(void)zdb_ts_close(&stream);
	return ZDB_OK;
}

static zdb_status_t run_doc_demo(void)
{
	zdb_status_t rc;
	zdb_doc_t doc;

	rc = zdb_doc_create(&g_db, "users", "u100", &doc);
	if (rc != ZDB_OK) {
		printk("doc: create failed rc=%d\n", (int)rc);
		return rc;
	}
	print_latest_doc_event("after create");

	(void)zdb_doc_field_set_string(&doc, "name", "Ada");
	(void)zdb_doc_field_set_bool(&doc, "active", true);

	rc = zdb_doc_save(&doc);
	if (rc != ZDB_OK) {
		printk("doc: save failed rc=%d\n", (int)rc);
		(void)zdb_doc_close(&doc);
		return rc;
	}
	print_latest_doc_event("after save");

	printk("doc: created and saved user u100\n");

	/*
	 * Serialize the document as a FlatBuffer for sending off-device. The
	 * stored copy stays in ZephyrDB's own format; passing a NULL buffer
	 * first asks how much space the export needs.
	 */
	{
		uint8_t fb_buf[256];
		size_t fb_len = 0U;
		zdb_status_t fb_rc;

		fb_rc = zdb_doc_export_flatbuffer(&doc, NULL, 0U, &fb_len);
		if ((fb_rc == ZDB_OK) && (fb_len <= sizeof(fb_buf))) {
			fb_rc = zdb_doc_export_flatbuffer(&doc, fb_buf, sizeof(fb_buf), &fb_len);
		}

		if (fb_rc == ZDB_OK) {
			printk("doc: exported %u bytes of FlatBuffer\n",
			       (unsigned int)fb_len);
		} else {
			printk("doc: flatbuffer export rc=%d\n", (int)fb_rc);
		}
	}

	(void)zdb_doc_close(&doc);

	rc = zdb_doc_delete(&g_db, "users", "u100");
	if (rc == ZDB_OK) {
		printk("doc: deleted user u100\n");
		print_latest_doc_event("after delete");
	}

	return ZDB_OK;
}

int main(void)
{
	zdb_status_t rc;
	int zms_rc;

	printk("zephyrdb-example: kitchen sink starting\n");

	zms_rc = init_zms(&g_zms);
	if (zms_rc != 0) {
		return 1;
	}

	g_cfg.kv_backend_fs = &g_zms;

	rc = zdb_init(&g_db, &g_cfg);
	if (rc != ZDB_OK) {
		printk("zdb_init failed rc=%d (%s)\n", (int)rc, zdb_status_str(rc));
		return 1;
	}

	print_health_and_stats("before");

	rc = run_kv_demo();
	if (rc != ZDB_OK) {
		printk("kv demo failed rc=%d (%s)\n", (int)rc, zdb_status_str(rc));
	}

	rc = run_settings_demo();
	if (rc != ZDB_OK) {
		printk("settings demo failed rc=%d (%s)\n", (int)rc, zdb_status_str(rc));
	}

	rc = run_ts_demo();
	if (rc != ZDB_OK) {
		printk("ts demo failed rc=%d (%s)\n", (int)rc, zdb_status_str(rc));
	}

	rc = run_doc_demo();
	if (rc != ZDB_OK) {
		printk("doc demo failed rc=%d (%s)\n", (int)rc, zdb_status_str(rc));
	}

	print_health_and_stats("after");
	zdb_ts_stats_reset(&g_db);

	zdb_shell_register(&g_db);
	printk("zephyrdb-example: ready. Try: zdb info, zdb kv list demo, "
	       "zdb ts read metrics, zdb doc create users u200\n");

	while (1) {
		k_sleep(K_SECONDS(1));
	}

	return 0;
}
