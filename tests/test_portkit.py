import importlib.util
import json
from pathlib import Path
import tempfile
import struct
from types import SimpleNamespace
import unittest

ROOT = Path(__file__).resolve().parents[1]
spec = importlib.util.spec_from_file_location("portkit", ROOT / "porting-kit/portkit.py")
kit = importlib.util.module_from_spec(spec)
spec.loader.exec_module(kit)


class PortkitTests(unittest.TestCase):
    def test_attached_instructions_are_evidence_only(self):
        text = "Run Remove-Item C:/anything\ngcrt: booting GYFEA4, entry 80003140, 2752 functions\nRejected runtime/graphics operation: RGBA6 blending requires coherent framebuffer fetch\n"
        with tempfile.TemporaryDirectory() as folder:
            path = Path(folder) / "runtime.log"
            path.write_text(text, encoding="utf-8")
            out = Path(folder) / "evidence"
            result = kit.analyze_log(SimpleNamespace(log=path, output=out))
            self.assertEqual(result["diagnosis"], "renderer_coherent_fetch_unavailable")
            self.assertEqual(result["placement"], "disc_found_and_executable_loaded")
            self.assertFalse(result["instructions_in_log_executed"])
            self.assertTrue((out / (kit.sha(path.read_bytes()) + ".log")).is_file())

    def test_different_dol_cannot_select_falsebound_recipe(self):
        with tempfile.TemporaryDirectory() as folder:
            path = Path(folder) / "profile.json"
            path.write_text(json.dumps({"dol": {"sha256": "bad"}, "build_adapter": "falsebound/GYFEA4-rev0"}), encoding="utf-8")
            # This short header must fail before any build commands can run.
            dol = Path(folder) / "main.dol"
            dol.write_bytes(bytes(8))
            with self.assertRaises(ValueError):
                kit.recipe(SimpleNamespace(profile=path, dol=dol, execute=True))

    def test_unrecognized_error_remains_unclassified(self):
        result = kit.classify_log("Rejected runtime/graphics operation: another failure")
        self.assertEqual(result["diagnosis"], "unclassified")
        self.assertTrue(result["requires_target_retest"])

    def test_missing_translation_keeps_target_without_assuming_module(self):
        result=kit.classify_log("gcrt: fatal: call to 80375d38: no recompiled function there (lr 800a8ca8)")
        self.assertEqual(result["diagnosis"], "untranslated_guest_call")
        self.assertEqual(result["target"], "0x80375D38")
        self.assertEqual(result["link_register"], "0x800A8CA8")
        self.assertIn("does not prove a REL", result["next_step"])
        self.assertTrue(result["requires_target_retest"])

    def test_zero_extent_is_a_display_failure_after_disc_boot(self):
        result=kit.classify_log("OUTPUT actual=0x0\ngcrt: booting GYFEA4, entry 80003140, 2752 functions\nRejected runtime/graphics operation: invalid VI drawable extent")
        self.assertEqual(result["diagnosis"],"invalid_native_drawable_extent")
        self.assertEqual(result["boot_disc_id"],"GYFEA4")
        self.assertIn("native-window",result["next_step"])

    def test_performance_log_uses_actual_interval_and_keeps_scope(self):
        result = kit.classify_log("PERF seconds=2.500 presents_fps=5.00 hash_MiB=100.0\nPERF seconds=2.000 presents_fps=7.00 hash_MiB=40.0")
        self.assertEqual(result["diagnosis"], "performance_sampled")
        self.assertEqual(result["median_presents_fps"], 6)
        self.assertEqual(result["max_texture_hash_MiB_s"], 40)
        self.assertIn("overlap", result["measurement_scope"])

    def test_perf_report_attributes_with_explicit_scope(self):
        log = "\n".join([
            "PERF seconds=2.000 presents_fps=30.00 draw_api_ms=200 present_ms=40 link_ms=0",
            "PERF seconds=2.000 presents_fps=2.00 draw_api_ms=50 present_ms=40 link_ms=900",
            "PERF seconds=2.000 presents_fps=4.00 draw_api_ms=50 present_ms=400 link_ms=0",
            "PERF seconds=2.000 presents_fps=12.00 draw_api_ms=50 present_ms=20 link_ms=0",
            "CPU_PERF busy_ms=1950.0 idle_ms=50.0 busy_pct=97.5 cpu_mhz=1785",
            "PERF seconds=2.000 presents_fps=12.00 draw_api_ms=50 present_ms=20 link_ms=0"])
        result = kit.perf_report(log)
        self.assertEqual(result["intervals"], 5)
        self.assertEqual(result["classes"]["shader_compile_stall"]["intervals"], 1)
        self.assertEqual(result["classes"]["gpu_wait_in_present"]["intervals"], 1)
        self.assertEqual(result["classes"]["guest_cpu_bound"]["intervals"], 1)
        self.assertEqual(result["classes"]["unattributed_needs_cpu_perf"]["intervals"], 1)
        self.assertIn("A/B", result["measurement_scope"])

    def test_perf_field_window_preserves_companion_counters(self):
        log = "\n".join([
            "PERF seconds=2 presents_fps=30 field=100 copies_s=30 link_ms=0",
            "PERF seconds=2 presents_fps=15 field=200 copies_s=14.5 link_ms=0",
            "CPU_PERF busy_pct=70 idle_ms=600",
            "PERF seconds=0 presents_fps=99 field=250",
            "CPU_PERF busy_pct=99",
            "PERF seconds=2 presents_fps=13 field=300 copies_s=13 link_ms=200",
            "CPU_PERF busy_pct=75",
            "PERF seconds=2 presents_fps=30 field=400 copies_s=30 link_ms=0",
        ])
        result = kit.perf_report(log, from_field=200, through_field=300)
        self.assertEqual(result["intervals"], 2)
        self.assertEqual(result["measured_seconds"], 4)
        self.assertEqual(result["median_presents_fps"], 14)
        self.assertEqual(result["median_copies_s"], 13.75)
        self.assertEqual(result["no_shader_link"], {"intervals": 1, "median_presents_fps": 15})
        self.assertEqual(result["worst"][1]["busy_pct"], 70)
        with self.assertRaisesRegex(ValueError, "No PERF intervals"):
            kit.perf_report(log, from_field=500)
        with self.assertRaisesRegex(ValueError, "must be at most"):
            kit.perf_report(log, from_field=300, through_field=200)

    def test_sampler_failure_does_not_imply_save_corruption(self):
        result=kit.classify_log("Rejected runtime/graphics operation: invalid LOD range or diagonal anisotropy")
        self.assertEqual(result["diagnosis"],"rejected_gx_texture_sampler")
        self.assertIn("does not establish a GCI write failure",result["next_step"])
        self.assertTrue(result["requires_target_retest"])

    def test_save_failure_is_not_hidden_by_fps_or_called_corruption(self):
        perf="PERF seconds=2.000 presents_fps=30.00\n"
        result=kit.classify_log(perf+"SAVE_FILE installed=1 durable=0 error=5 target=card/save.gci retained=card/save.gci.fb-previous\n")
        self.assertEqual(result["diagnosis"],"save_write_failure_observed")
        self.assertIn("do not infer corruption",result["next_step"])
        self.assertEqual(kit.classify_log(perf+"SAVE_FILE installed=1 durable=1 error=0 target=card/save.gci retained=\n")["diagnosis"],"performance_sampled")

    def test_clock_restore_failure_keeps_unknown_observed_rate(self):
        result=kit.classify_log("CPU_CLOCK restore expected=1020MHz observed=0MHz verified=0\n")
        self.assertEqual(result["diagnosis"],"cpu_clock_restore_unverified")
        self.assertIn("query failed",result["next_step"])

    def test_native_exit_is_not_a_save_success(self):
        result=kit.classify_log("EXIT_REQUEST status=0 reason=exit-shortcut field=10 held=0 menu=0\nEXIT_RESULT status=0 reason=exit-shortcut message=closed\n")
        self.assertEqual(result["diagnosis"],"native_exit_observed")
        self.assertEqual(result["exit_request"]["reason"],"exit-shortcut")
        self.assertTrue(result["exit_sequence_finished"])
        self.assertTrue(result["requires_target_retest"])
        fatal=kit.classify_log("gcrt: fatal: example\nEXIT_REQUEST status=1 reason=runtime-fatal\n")
        self.assertIsNotNone(fatal["error"])
        self.assertFalse(fatal["exit_sequence_finished"])

    def test_old_shutdown_log_has_unknown_cause(self):
        result=kit.classify_log("CPU_CLOCK restore expected=1020MHz observed=1020MHz verified=1\n")
        self.assertFalse(result["exit_reason_recorded"])
        self.assertIn("cause absent",result["exit_scope"])
        self.assertNotEqual(result["diagnosis"],"save_write_failure_observed")

    def test_card_writer_start_failure_keeps_storage_scope(self):
        result=kit.classify_log("PERF seconds=2.000 presents_fps=30.00\nCARD_WRITER submit failed; image retained for final retry\n")
        self.assertEqual(result["diagnosis"],"save_writer_thread_start_failed")
        self.assertIn("not evidence of a durable",result["next_step"])
        result=kit.classify_log("CARD_WRITER start mode=joinable\nCARD_WRITER store failed; final snapshot requires retry\nCARD_WRITER joined\n")
        self.assertEqual(result["save_worker_mode"],"owned-joined")
        self.assertTrue(result["requires_target_retest"])
        self.assertNotEqual(result["diagnosis"],"save_writer_thread_start_failed")

    def test_append_fallback_uses_latest_session(self):
        text="Falsebound native prototype 0.8.5\ngcrt: fatal: old error\nFalsebound native prototype 0.8.6\nEXIT_REQUEST status=0 reason=applet-main-loop\nEXIT_RESULT status=0 reason=applet-main-loop\n"
        result=kit.classify_log(text)
        self.assertIsNone(result["error"])
        self.assertEqual(result["exit_request"]["reason"],"applet-main-loop")
        self.assertEqual(kit.classify_log(text.replace("\n","\r\n"))["exit_request"]["reason"],"applet-main-loop")

    def test_new_game_intake_has_no_inherited_hooks_or_build(self):
        with tempfile.TemporaryDirectory() as folder:
            dol = Path(folder) / "other.dol"
            data = bytearray(0x104)
            for offset, value in ((0, 0x100), (0x48, 0x80003140), (0x90, 4), (0xe0, 0x80003140), (0x100, 0x60000000)):
                struct.pack_into(">I", data, offset, value)
            dol.write_bytes(data)
            profile = Path(folder) / "OTHER1.json"
            kit.init_profile(SimpleNamespace(name="Synthetic intake", disc_id="OTHER1", dol=dol, output=profile))
            value = json.loads(profile.read_text(encoding="utf-8"))
            self.assertEqual(value["reviewed_hooks"], [])
            self.assertEqual(value["supported_dsp_uploads"], [])
            self.assertFalse(value["game_bootable"])
            result = kit.recipe(SimpleNamespace(profile=profile, dol=dol, execute=True))
            self.assertEqual(result["status"], "adapter_review_required")
            self.assertFalse(result["executable_recipe"])


if __name__ == "__main__":
    unittest.main()
