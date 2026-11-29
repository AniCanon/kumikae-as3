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
			var position:Vector2 = new Vector2(3, 4);
			var tint:Color = new Color(1, 0, 0, 1);
			var points:Vector.<Vector2> = new <Vector2>[position];
			var colors:Vector.<Color> = new <Color>[tint];
			var mixed:Array = await Task.run(containers, points, colors, [position, tint]);
			var vectorCopy:Vector2 = mixed[0] as Vector2;
			var colorCopy:Color = mixed[1] as Color;
			var image:Image = await Task.run(pixels, position, tint);
			var pixel:Color = image.getPixel(1, 0);
			var copied:Boolean = position.x == 3 && image.getWidth() == 5 && image.getHeight() == 1;
			status = blocked && refusedContainer && copied && vectorCopy.x == 3 && colorCopy.r == 1 && pixel.r == 1 && pixel.g == 0 && pixel.a == 1 ? "ok" : "wrong";
		}

		private static function containers(points:Vector.<Vector2>, colors:Vector.<Color>, mixed:Array):Array {
			var p:Vector2 = mixed[0] as Vector2;
			var c:Color = mixed[1] as Color;
			return p.x == points[0].x && c.r == colors[0].r ? [points[0], colors[0]] : [];
		}

		private static function unsafeConstructorArgument():int {
			var list:* = [1, 2];
			var v:Vector2 = new Vector2(list, 0);
			return int(v.x);
		}

		private static function unsafeImageOperation():int {
			var image:Image = Image.createEmpty(1, 1, false, Image.FORMAT_RGBA8);
			return image.getDataSize() > 0 ? 1 : 0;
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
