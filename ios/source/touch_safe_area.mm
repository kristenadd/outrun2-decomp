// The touch controls stay inside the safe area (the Dynamic Island / notch
// side and the home indicator) of the game's window.
#include "touch_controls.hpp"
#import <UIKit/UIKit.h>
namespace outrun::ios::touch {
Insets safe_area(){
    Insets out;
    for(UIScene* scene in UIApplication.sharedApplication.connectedScenes){
        if(![scene isKindOfClass:[UIWindowScene class]])continue;
        for(UIWindow* window in ((UIWindowScene*)scene).windows){
            if(window.hidden)continue;
            const CGSize size=window.bounds.size;
            if(size.width<1||size.height<1)continue;
            const UIEdgeInsets e=window.safeAreaInsets;
            out.left=float(e.left/size.width);out.right=float(e.right/size.width);
            out.top=float(e.top/size.height);out.bottom=float(e.bottom/size.height);
            return out;
        }
    }
    return out;
}
}
