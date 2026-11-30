#include "check.h"
#include "builtins.h"
#include "names.h"

using namespace kas3;

static void settle(Compilation &p_compilation) {
	while (auto *unit = p_compilation.next_unchecked()) p_compilation.check_bodies(*unit);
	p_compilation.settle_doubt();
}

static void interface_dispatch_edits() {
	Compilation project;
	project.add("Job.as", R"AS(package { public class Job {
		public static function work():int { return through(new Safe()); }
		private static function through(op:Op):int { return op.run(); }
		public function go():void { Task.run(work); }
	} })AS");
	project.add("Op.as", "package { public interface Op { function run():int; } }");
	project.add("Safe.as", "package { public class Safe implements Op { public function run():int { return 0; } } }");
	const std::string idle = "package { public class Other { static var shared:int; public function run():int { return shared; } } }";
	const std::string possible = "package { public class Other implements Op { static var shared:int; public function run():int { return shared; } } }";
	auto *other = project.add("Other.as", idle);
	project.prepare();
	settle(project);
	CHECK_EQ(project.format_diagnostics(false), std::string());
	CHECK(project.update({ { other, parse_file("Other.as", possible) } }));
	settle(project);
	CHECK(project.format_diagnostics(false).find("worker code cannot access mutable global 'Other.shared'") != std::string::npos);
	CHECK(project.update({ { other, parse_file("Other.as", idle) } }));
	settle(project);
	CHECK_EQ(project.format_diagnostics(false), std::string());
	CHECK(project.update({ { other, parse_file("Other.as", "package { public class Other extends Safe {} }") } }));
	settle(project);
	CHECK_EQ(project.format_diagnostics(false), std::string());
	const char *override = "package { public class Other extends Safe { static var shared:int; override public function run():int { return shared; } } }";
	CHECK(project.update({ { other, parse_file("Other.as", override) } }));
	settle(project);
	CHECK(project.format_diagnostics(false).find("worker code cannot access mutable global 'Other.shared'") != std::string::npos);
}

static void worker_values_and_defaults() {
	Compilation project;
	project.add(GODOT_DECLARATIONS_PATH, godot_declarations(), true);
	project.add("Job.as", R"(package { import godot.*; public class Job {
		private static const lookup:Array = [1];
		private static const count:int = 2;
		private static var shared:int;
		private static function pick(n:int = shared):int { return n; }
		public static function work():void {
			var point:Vector3 = new Vector3(1, 2, 3);
			var scaled:Vector3 = point * 2;
			var unit:Vector3 = point.normalized();
			var shade:Color = new Color(0, 0, 0).lerp(new Color(1, 1, 1), 0.5);
			var packed:PackedInt32Array = new PackedInt32Array();
			packed[0] = int(point.length());
			trace(packed[0], lookup.length, pick(), count, point.x);
		}
		public function start():void { Task.run(work); }
	} })");
	project.check();
	const auto report = project.format_diagnostics(false);
	for (const auto *message : { "worker code cannot use operator '*' on Godot 'Vector3'", "worker code cannot use Godot 'Vector3.normalized'",
			"worker code cannot use Godot 'Color.lerp'", "worker code cannot index Godot 'PackedInt32Array'",
			"worker code cannot access shared constant 'Job.lookup'", "worker code cannot access mutable global 'Job.shared'" }) {
		CHECK(report.find(message) != std::string::npos);
	}
	CHECK(report.find("Job.count") == std::string::npos);
	CHECK(report.find("Vector3.length") == std::string::npos);
	CHECK(report.find("Vector3.x") == std::string::npos);
}

int main() {
	worker_values_and_defaults();
	interface_dispatch_edits();
	const std::string root = "package { public class Game { public static function job():int { return Util.middle(); } "
			"public function start():void { Task.run(job); } } }";
	const std::string clean = "package { public class Util { private static var shared:int; public static function middle():int { return 7; } } }";
	const std::string bad = "package { public class Util { private static var shared:int; public static function middle():int { return shared; } } }";
	Compilation incremental;
	auto *game = incremental.add("Game.as", root);
	auto *util = incremental.add("Util.as", bad);
	auto *other = incremental.add("Other.as", "package { public class Other {} }");
	incremental.prepare();
	settle(incremental);
	const auto where = incremental.format_diagnostics(false);
	CHECK(where.find("Util.as:1:107: error: worker code cannot access mutable global 'Util.shared'") != std::string::npos);
	const auto scanned = incremental.counts().worker_bodies;
	CHECK(scanned >= 2);
	CHECK(incremental.update({ { other, parse_file("Other.as", "package { public class Other { public var unrelated:int; } }") } }));
	settle(incremental);
	CHECK_EQ(incremental.counts().worker_bodies, scanned);
	CHECK(incremental.update({ { util, parse_file("Util.as", clean) } }));
	settle(incremental);
	CHECK_EQ(incremental.format_diagnostics(false), std::string());
	CHECK(incremental.update({ { util, parse_file("Util.as", bad) } }));
	settle(incremental);
	CHECK_EQ(incremental.format_diagnostics(false), where);
	CHECK(incremental.update({ { game, parse_file("Game.as", "package { public class Game {} }") } }));
	settle(incremental);
	CHECK_EQ(incremental.format_diagnostics(false), std::string());

	Compilation worker;
	worker.add(GODOT_DECLARATIONS_PATH, godot_declarations(), true);
	worker.add("Game.as", R"AS(package {
		import kumikae.concurrent.Worker;
		public class Game {
			public function start():void { new Worker.<int,int>(Handler, reply, fail); }
			private function reply(id:uint, n:int):void {}
			private function fail(id:uint, problem:String):void {}
		}
	}
	import godot.*;
	interface Handle { function onMessage(n:int):int; }
	class Handler implements Handle {
		public function onMessage(n:int):int { helper(); return n; }
		private function helper():void { new Node2D(); Input.isActionPressed("jump"); }
	}
	)AS");
	worker.check();
	auto report = worker.format_diagnostics(false);
	CHECK(report.find("worker code cannot construct a Godot Node") != std::string::npos);
	CHECK(report.find("worker code cannot access Godot singleton 'Input'") != std::string::npos);
	Compilation services;
	services.add(GODOT_DECLARATIONS_PATH, godot_declarations(), true);
	services.add("Jobs.as", R"(package { import godot.*; public class Jobs {
		public static function launch():void { Task.run(bad); }
		private static function bad():void { OS.delayMsec(10); }
	} })");
	services.check();
	CHECK(services.format_diagnostics(false).find("worker code cannot access Godot singleton 'OS'") != std::string::npos);
	Compilation engine;
	engine.add(GODOT_DECLARATIONS_PATH, godot_declarations(), true);
	engine.add("EngineJob.as", R"(package { import godot.*; public class EngineJob {
		public static function launch():void { Task.run(bad); }
		private static function bad():int {
			var mesh:ArrayMesh = new ArrayMesh();
			Image.loadFromFile("res://data.png");
			var pixels:Image = Image.createEmpty(1, 1, false, Image.FORMAT_RGBA8);
			return pixels.getDataSize() + int(pixels.getInstanceID()) + pixels.getWidth();
		}
	} })");
	engine.check();
	const auto diagnostics = engine.format_diagnostics(false);
	CHECK(diagnostics.find("worker code cannot construct Godot 'ArrayMesh'") != std::string::npos);
	CHECK(diagnostics.find("worker code cannot use Godot 'Image.getDataSize'") != std::string::npos);
	CHECK(diagnostics.find("worker code cannot use Godot 'Image.loadFromFile'") != std::string::npos);
	CHECK(diagnostics.find("getInstanceID") == std::string::npos);
	CHECK(diagnostics.find("getWidth") == std::string::npos);
	Compilation input;
	input.add(GODOT_DECLARATIONS_PATH, godot_declarations(), true);
	input.add("Jobs.as", R"(package { import godot.*; public class Jobs {
		public static function launch():void { Task.run(read, new <Image>[]); }
		private static function read(images:Vector.<Image>):void {}
	} })");
	input.check();
	CHECK(input.format_diagnostics(false).find("Task.run requires copyable worker parameters") != std::string::npos);
	Compilation accessors;
	accessors.add("Access.as", R"AS(package {
		public class Access {
			private static var shared:int;
			private static function get value():int { return shared; }
			private static function set value(n:int):void { shared = n; }
			private static function job():int {
				var unused:Function = function():void { shared++; };
				return value;
			}
			public function launch():void { Task.run(job); }
		}
	})AS");
	accessors.check();
	Diagnostics scratch;
	const auto &issues = accessors.files().back()->reported(scratch);
	CHECK_EQ(issues.count(), 1);
	CHECK(accessors.format_diagnostics(false).find("Access.as:4:53: error: worker code cannot access mutable global 'Access.shared'") != std::string::npos);
	return check::finish();
}
