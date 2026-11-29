#include "check.h"
#include "builtins.h"
#include "names.h"

using namespace kas3;

static void settle(Compilation &p_compilation) {
	while (auto *unit = p_compilation.next_unchecked()) p_compilation.check_bodies(*unit);
	p_compilation.settle_doubt();
}

int main() {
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
