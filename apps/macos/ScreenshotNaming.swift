import AppKit
import Vision

/// Runs only on a save request, on a worker queue, with the final crop.
enum ScreenshotNaming {
    static func suggestedName(for image:CGImage, enabled:Bool, date:Date = Date()) -> String {
        let title = enabled ? autoreleasepool { contentTitle(image) } : nil
        return CaptureBackend.screenshotName(title:title,date:date)
    }

    private static func preview(_ image:CGImage) -> CGImage {
        let edge = max(image.width,image.height)
        guard edge>1800 else{return image}
        let ratio = 1800.0 / Double(edge)
        let w=max(1,Int(Double(image.width)*ratio)), h=max(1,Int(Double(image.height)*ratio))
        guard let context=CGContext(data:nil,width:w,height:h,bitsPerComponent:8,bytesPerRow:0,
                                    space:CGColorSpaceCreateDeviceRGB(),
                                    bitmapInfo:CGImageAlphaInfo.premultipliedLast.rawValue) else{return image}
        context.interpolationQuality = .medium
        context.draw(image,in:CGRect(x:0,y:0,width:w,height:h))
        return context.makeImage() ?? image
    }

    static func contentTitle(_ original:CGImage) -> String? {
        guard min(original.width,original.height)>=32 else{return nil}
        let image=preview(original)
        let handler=VNImageRequestHandler(cgImage:image,options:[:])
        if let text=try? LocalOCR.request() {
            text.minimumTextHeight=0.012
            try? handler.perform([text])
            var best=0.0,title:String?
            for box in text.results ?? [] {
                guard let match=box.topCandidates(1).first else{continue}
                var buffer=[CChar](repeating:0,count:128)
                let score=sl_title_candidate(match.string.precomposedStringWithCanonicalMapping,
                    box.boundingBox.height,1-box.boundingBox.maxY,Double(match.confidence),&buffer,128)
                if score>best { best=score; title=String(cString:buffer) }
            }
            if let title {return title}
        }
        let request=VNClassifyImageRequest()
        let faces=VNDetectFaceRectanglesRequest()
        try? handler.perform([request,faces])
        // Ignore small avatars. Only count prominent faces, never identify people.
        let count=faces.results?.filter{$0.boundingBox.height>=0.15}.count ?? 0
        if count>0{return count==1 ? L("人像","Portrait"):L("合影","Group photo")}
        return subject((request.results ?? []).map{($0.identifier,$0.confidence)})
    }

    // Prefer specific classes over their broad parents when Vision reports both.
    private static let subjects:[String:String] = [
        "penguin":"企鹅","parrot":"鹦鹉","owl":"猫头鹰","zebra":"斑马","eagle":"鹰",
        "cat":"猫","dog":"狗","horse":"马","rabbit":"兔子","panda":"熊猫","bear":"熊",
        "butterfly":"蝴蝶","fish":"鱼","tiger":"老虎","lion":"狮子","elephant":"大象",
        "rose":"玫瑰","dahlia":"大丽花","sunflower":"向日葵","tulip":"郁金香","tree":"树木",
        "car":"汽车","motorcycle":"摩托车","bicycle":"自行车","train":"列车","boat":"船",
        "airplane":"飞机","bus":"公交车","truck":"卡车","bridge":"桥梁","road":"道路",
        "mountain":"山景","hill":"山丘","beach":"海滩","river":"河流","lake":"湖泊",
        "ocean":"海洋","forest":"森林","waterfall":"瀑布","rainbow":"彩虹","snow":"雪景",
        "city":"城市","tower":"高塔","house":"房屋","castle":"城堡","garden":"花园",
        "coffee":"咖啡","tea":"茶","cake":"蛋糕","bread":"面包","pizza":"披萨","fruit":"水果",
        "painting":"绘画","chart":"图表","map":"地图","book":"书籍","keyboard":"键盘",
        "computer":"电脑","camera":"相机","guitar":"吉他","ball":"球","shoes":"鞋子",
        "flower":"花卉","bird":"鸟类","animal":"动物","plant":"植物","food":"美食",
        "vehicle":"交通工具","building":"建筑","sky":"天空","water":"水景","art":"艺术",
        "document":"文档","outdoor":"户外景色"
    ]
    static func subject(_ matches:[(String,Float)]) -> String? {
        let parents:Set<String>=["animal","plant","vehicle","food","building","sky","water","art","document","outdoor"]
        let candidates=matches.filter{$0.1>=0.48 && subjects[$0.0] != nil}
        guard let highest=candidates.map({$0.1}).max() else{return nil}
        let top=candidates.filter{$0.1>=highest-0.08}
        let rank:(String)->Int={parents.contains($0) ? 0 : (["bird","flower"].contains($0) ? 1:2)}
        guard let name=top.max(by:{rank($0.0) < rank($1.0)})?.0,let zh=subjects[name] else{return nil}
        return L(zh,name.capitalized)
    }
}

/// Suggest a distinct name. Some system save panels still ask to replace and
/// return the originally typed URL. The writer enforces exclusivity at commit.
final class ScreenshotSavePanelDelegate:NSObject,NSOpenSavePanelDelegate {
    func panel(_ sender:Any,userEnteredFilename filename:String,confirmed okFlag:Bool)->String? {
        guard okFlag,let panel=sender as? NSSavePanel,let folder=panel.directoryURL,
              !filename.isEmpty,!filename.contains("/") else{return filename}
        let hasExtension=filename.lowercased().hasSuffix(".png")
        let name=hasExtension ? filename:filename+".png"
        let url=CaptureBackend.availableURL(folder.appendingPathComponent(name))
        return hasExtension ? url.lastPathComponent:url.deletingPathExtension().lastPathComponent
    }
}

enum ScreenshotSavePanel {
    static func make(folder:URL?,name:String) -> NSSavePanel {
        let panel=NSSavePanel()
        panel.title=L("保存截图","Save Screenshot")
        panel.allowedContentTypes=[.png]
        panel.canCreateDirectories=true
        panel.directoryURL=folder
        panel.nameFieldStringValue=name
        return panel
    }
    static func choose(folder:URL?,name:String) -> URL? {
        let panel=make(folder:folder,name:name)
        let delegate=ScreenshotSavePanelDelegate()
        panel.delegate=delegate
        return withExtendedLifetime(delegate) { panel.runModal() == .OK ? panel.url:nil }
    }
}
