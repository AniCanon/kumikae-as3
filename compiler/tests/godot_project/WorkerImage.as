package {
	import godot.*;

	public class WorkerImage extends Node {
		public var status:String;

		public function start():void { build(); }

		private async function build():void {
			if (!Task.supportsWorkerType("Image")) { status = "unsupported"; return; }
			var blocked:Boolean;
			try { await Task.run(unsafeImageOperation); }
			catch (e:Error) { blocked = e.message.indexOf("unavailable in an isolated worker") >= 0; }
			var refusedContainer:Boolean;
			try { await Task.run(unsafeConstructorArgument); }
			catch (e:Error) { refusedContainer = e.message.indexOf("worker argument") >= 0; }
			var data:PackedInt32Array = new PackedInt32Array();
			data.pushBack(7);
			var path:PackedInt32Array = await Task.run(computePath, data);
			var services:Boolean = await Task.run(checkServices);
			var firstResource:Task.<Array> = Task.run(makeResource);
			var secondResource:Task.<Array> = Task.run(makeResource);
			var same:Array = await firstResource;
			var other:Array = await secondResource;
			var resource:Image = same[1] as Image;
			var identity:Boolean = same[0] == resource.getInstanceID() && same[1] == same[2] && other[1] != resource && other[1] == other[2];
			var graph:AStar2D = await Task.run(makeGraph);
			identity = identity && graph.hasPoint(3);
			var packed:Boolean = data.get(0) == 7 && path.get(0) == 42 && path.size() == 2 && path.get(1) == 2;
			var position:Vector2 = new Vector2(3, 4);
			var tint:Color = new Color(1, 0, 0, 1);
			var points:Vector.<Vector2> = new <Vector2>[position];
			var colors:Vector.<Color> = new <Color>[tint];
			var mixed:Array = await Task.run(containers, points, colors, [position, tint]);
			var vectorCopy:Vector2 = mixed[0] as Vector2;
			var colorCopy:Color = mixed[1] as Color;
			var image:Image = await Task.run(pixels, position, tint);
			var refusedImage:Boolean;
			try { await Task.run(unbox, [{ resource: image }]); }
			catch (e:Error) { refusedImage = e.message.indexOf("Cannot copy the arguments") >= 0; }
			var pixel:Color = image.getPixel(1, 0);
			var copied:Boolean = position.x == 3 && image.getWidth() == 5 && image.getHeight() == 1;
			status = identity && services && packed && blocked && refusedImage && refusedContainer && copied && vectorCopy.x == 3 && colorCopy.r == 1 && pixel.r == 1 && pixel.g == 0 && pixel.a == 1 ? "ok" : "wrong";
		}

		private static function makeResource():Array {
			var image:Image = Image.createEmpty(1, 1, false, Image.FORMAT_RGBA8);
			return [image.getInstanceID(), image, image];
		}

		private static function makeGraph():AStar2D {
			var graph:AStar2D = new AStar2D();
			graph.addPoint(3, new Vector2(0, 0), 1);
			return graph;
		}

		private static function computePath(data:PackedInt32Array):PackedInt32Array {
			var graph:AStar2D = new AStar2D();
			graph.addPoint(1, new Vector2(0, 0), 1);
			graph.addPoint(2, new Vector2(3, 4), 1);
			graph.connectPoints(1, 2, true);
			var ids:PackedInt64Array = graph.getIDPath(1, 2, false);
			data.set(0, 42);
			data.pushBack(int(ids.get(1)));
			return data;
		}

		private static function checkServices():Boolean {
			var point:Vector3 = Geometry3D.getClosestPointToSegment(new Vector3(2, 5, 0), new Vector3(0, 0, 0), new Vector3(4, 0, 0));
			return point.x == 2 && point.y == 0 && Time.getTicksUsec() >= 0 && OS.getProcessorCount() > 0 &&
				Geometry2D.isPointInCircle(new Vector2(1, 1), new Vector2(1, 2), 2) &&
				Marshalls.base64ToUTF8(Marshalls.utf8ToBase64("Kumikae")) == "Kumikae" &&
				FileAccess.fileExists("res://project.godot") && DirAccess.dirExistsAbsolute("res://") &&
				!ResourceLoader.hasCached("res://absent-worker-probe.res");
		}

		private static function containers(points:Vector.<Vector2>, colors:Vector.<Color>, mixed:Array):Array {
			var p:Vector2 = mixed[0] as Vector2;
			var c:Color = mixed[1] as Color;
			return p.x == points[0].x && c.r == colors[0].r ? [points[0], colors[0]] : [];
		}

		private static function unbox(list:Array):int { return list.length; }

		private static function unsafeConstructorArgument():int {
			var list:* = [1, 2];
			var v:Vector2 = new Vector2(list, 0);
			return int(v.x);
		}

		private static function unsafeImageOperation():int {
			var image:Image = Image.createEmpty(1, 1, false, Image.FORMAT_RGB8);
			return image.getWidth();
		}

		private static function pixels(position:Vector2, tint:Color):Image {
			var width:int = int(position.length());
			position.x = 19;
			var image:Image = Image.createEmpty(width, 1, false, Image.FORMAT_RGBA8);
			image.fill(new Color(0, 1, 0, 1));
			if (tint.r == 1 && tint.g == 0 && tint.b == 0 && tint.a == 1 && position.x == 19 && position.y == 4 &&
					image.getWidth() == width && image.getHeight() == 1 && image.getPixel(0, 0).g == 1) {
				image.setPixel(1, 0, tint);
			}
			return image;
		}
	}
}
